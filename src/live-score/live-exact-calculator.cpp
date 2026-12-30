#include "live-score/live-exact-calculator.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace {

// 游戏在音符时刻之后的第一帧结算，60fps下平均晚半帧（实测校准为8ms），窗口按结算时刻判断。
// 这也使恰在窗口起止拍上的音符不受谱面时刻浮点误差影响：起点在窗内，终点在窗外。
constexpr double SETTLE_DELAY_SECONDS = 0.008;
constexpr float FEVER_SCORE_FACTOR = 1.5f;
constexpr int PRAISE_COUNT = 5;

// 游戏逐步按float32舍入。经volatile落一次内存，防止编译器把乘法与其后的加法合并成FMA
// （GCC在arm64上默认会合并），那样会少一次舍入。
float roundToFloat(float value) {
    volatile float rounded = value;
    return rounded;
}

// 窗口为[start, end)
bool isActive(const IngameEffectDetail& effect, double noteTime) {
    double settleTime = noteTime + SETTLE_DELAY_SECONDS;
    return effect.startTime <= settleTime && settleTime < effect.endTime;
}

// 未提供playLevel时等级系数为1（与5级相同）
float getBaseTotalScore(int power, const std::optional<int>& playLevel) {
    float levelFactor = roundToFloat(float(playLevel.value_or(5) - 5) * 0.005f) + 1.0f;
    return std::floor(levelFactor * float(4 * power));
}

} // namespace

std::vector<IngameEffectDetail> LiveExactCalculator::getSkillDetails(
    const std::vector<double>& skills,
    const std::vector<MusicNoteBase>& musicSkills
) const
{
    std::vector<IngameEffectDetail> effects{};
    int count = std::min(skills.size(), musicSkills.size());
    effects.reserve(count);
    for (int i = 0; i < count; ++i) {
        effects.push_back(IngameEffectDetail{
            .startTime = musicSkills[i].time,
            .endTime = musicSkills[i].time + 5.0,
            .effect = skills[i],
        });
    }
    return effects;
}

std::optional<IngameEffectDetail> LiveExactCalculator::getFeverDetail(const MusicScore& musicScore) const
{
    if (musicScore.fevers.empty() || musicScore.notes.empty()) {
        return std::nullopt;
    }

    double startTime = 0.0;
    for (const auto& fever : musicScore.fevers) {
        startTime = std::max(startTime, fever.time);
    }

    std::vector<MusicNote> notesAfterFever{};
    for (const auto& note : musicScore.notes) {
        if (note.time >= startTime) {
            notesAfterFever.push_back(note);
        }
    }
    if (notesAfterFever.empty()) {
        return std::nullopt;
    }
    int feverNoteCount = std::min<int>(notesAfterFever.size(), std::floor(musicScore.notes.size() / 10.0));
    feverNoteCount = std::max(feverNoteCount, 1);
    return IngameEffectDetail{
        .startTime = startTime,
        .endTime = notesAfterFever[feverNoteCount - 1].time,
        .effect = 50.0,
    };
}

LiveExactDetail LiveExactCalculator::calculate(
    int power,
    const std::vector<double>& skills,
    int liveType,
    const MusicScore& musicScore,
    int multiSumPower,
    const std::optional<MusicScore>& feverMusicScore,
    const std::optional<int>& playLevel
)
{
    if (musicScore.notes.empty()) {
        throw std::invalid_argument("musicScore.notes must not be empty");
    }
    if (dataProvider.masterData->ingameNotes.empty()) {
        throw std::runtime_error("ingameNotes master data is not loaded");
    }
    if (dataProvider.masterData->ingameCombos.empty()) {
        throw std::runtime_error("ingameCombos master data is not loaded");
    }

    auto skillEffects = getSkillDetails(skills, musicScore.skills);
    std::optional<IngameEffectDetail> fever = std::nullopt;
    if (Enums::LiveType::isMulti(liveType)) {
        fever = getFeverDetail(feverMusicScore.value_or(musicScore));
    }

    std::vector<double> noteCoefficients{};
    std::vector<bool> isComboTick{};
    noteCoefficients.reserve(musicScore.notes.size());
    isComboTick.reserve(musicScore.notes.size());
    for (const auto& note : musicScore.notes) {
        auto& ingameNote = findOrThrow(dataProvider.masterData->ingameNotes, [&](const IngameNote& it) {
            return it.id == note.type;
        }, [&]() { return "Ingame note not found for type=" + std::to_string(note.type); });
        noteCoefficients.push_back(ingameNote.scoreCoefficient);
        isComboTick.push_back(ingameNote.ingameNoteType == "long_combo_auto");
    }
    float coefficientTotal = float(std::accumulate(noteCoefficients.begin(), noteCoefficients.end(), 0.0));
    if (!(coefficientTotal > 0.0f)) {
        throw std::runtime_error("musicScore note coefficient total must be positive");
    }
    float baseNoteScore = getBaseTotalScore(power, playLevel) / coefficientTotal;

    float noteTotal = 0.0f;
    LiveExactDetail detail{};
    detail.notes.reserve(musicScore.notes.size());
    for (int i = 0; i < (int)musicScore.notes.size(); ++i) {
        const auto& note = musicScore.notes[i];
        // 长条combo tick先计分后加combo，用的是加入自己之前的combo；其余音符相反
        int combo = isComboTick[i] ? std::max(i, 1) : i + 1;
        auto& ingameCombo = findOrThrow(dataProvider.masterData->ingameCombos, [&](const IngameCombo& it) {
            return it.fromCount <= combo && combo <= it.toCount;
        }, [&]() { return "Ingame combo not found for combo=" + std::to_string(combo); });

        std::vector<double> effectBonuses{};
        float skillFactor = 1.0f;
        for (const auto& effect : skillEffects) {
            if (isActive(effect, note.time)) {
                effectBonuses.push_back(effect.effect);
                skillFactor += float(effect.effect / 100.0);
            }
        }

        // 乘法顺序与游戏一致，判定系数恒为1（全PERFECT）
        float coefficient = skillFactor * float(noteCoefficients[i]) * float(ingameCombo.scoreCoefficient);
        float score = std::max(coefficient * baseNoteScore, 1.0f);
        if (fever.has_value() && isActive(*fever, note.time)) {
            effectBonuses.push_back(fever->effect);
            score *= FEVER_SCORE_FACTOR;
        }
        score = roundToFloat(score);

        detail.notes.push_back(LiveExactNoteDetail{
            .noteCoefficient = noteCoefficients[i],
            .comboCoefficient = ingameCombo.scoreCoefficient,
            .judgeCoefficient = 1.0,
            .effectBonuses = std::move(effectBonuses),
            .score = score,
        });
        noteTotal += score;
    }
    if (!std::isfinite(noteTotal)) {
        throw std::invalid_argument("skills are too large: the score is out of float32 range");
    }
    detail.total = std::floor(noteTotal);

    if (Enums::LiveType::isMulti(liveType)) {
        int powerSum = multiSumPower > 0 ? multiSumPower : power * 5;
        detail.activeBonus = PRAISE_COUNT * double(std::floor(0.015f * float(powerSum)));
        detail.total += detail.activeBonus;
    }
    return detail;
}
