#include "live-score/chart-scorer.h"

#include "data-provider/master-data.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>

namespace {

constexpr double skillDuration = 5.0;       // 所有加分效果的持续时间
constexpr double feverScoreFactor = 1.5;
constexpr double longNoteJudgeTime = 0.125; // 客户端LiveConfig.JudgeTime

double frames(double count) { return count / 60.0; }

// 能以Perfect结算的时刻范围，相对note（秒）
struct SettleRange {
    double earliest;
    double latest;
};

// 数值来自主数据ingameJudgeFrames（单位1/60秒）。Flick类长条尾和摩擦类提前触发时
// 锁存到note时刻才结算，所以不能提前；combo tick和中继自动结算，不能移动
std::optional<SettleRange> perfectSettleRange(const ChartNote& note) {
    switch (note.category) {
        case ChartNoteCategory::tap:
            if (note.hasParent) return SettleRange{-frames(3.5), frames(4)};
            [[fallthrough]];
        case ChartNoteCategory::longHead: {
            double perfect = frames(note.critical ? 3.3 : 2.5);
            return SettleRange{-perfect, perfect};
        }
        case ChartNoteCategory::flick: {
            if (note.hasParent) return SettleRange{0, frames(4)};
            double perfect = frames(note.critical ? 3.5 : 2.5);
            return SettleRange{-perfect, perfect};
        }
        case ChartNoteCategory::frictionFlick:
            return SettleRange{0, longNoteJudgeTime};
        case ChartNoteCategory::friction:
            return SettleRange{0, note.hasParent ? frames(6.5) : frames(5)};
        case ChartNoteCategory::frictionLong:
            return SettleRange{0, longNoteJudgeTime};
        default:
            return std::nullopt;
    }
}

const char* noteTypeName(const ChartNote& note) {
    switch (note.category) {
        case ChartNoteCategory::tap: return note.hasParent ? "long_end" : "normal";
        case ChartNoteCategory::longHead: return "long";
        case ChartNoteCategory::flick: return note.hasParent ? "long_end_flick" : "flick";
        case ChartNoteCategory::friction: return note.hasParent ? "friction_long_end" : "friction";
        case ChartNoteCategory::frictionLong: return "friction_long";
        case ChartNoteCategory::frictionFlick: return "friction_flick";
        default: return "";
    }
}

float comboFactorOf(int combo) {
    int step = std::clamp((combo - 1) / 100, 0, 10);
    return static_cast<float>(1.0 + step * 0.01);
}

double normalCdfIntegral(double x) {
    constexpr double sqrt2 = 1.4142135623730950488;
    constexpr double sqrt2Pi = 2.5066282746310005024;
    return x * 0.5 * std::erfc(-x / sqrt2) + std::exp(-0.5 * x * x) / sqrt2Pi;
}

// 打击时刻~N(aim, sigma)，结算再晚[0, frame)均匀分布；返回结算早于bound的概率
double settleBeforeProbability(double bound, double aim, double sigma, double frame) {
    if (sigma < frame * 1e-3) return std::clamp((bound - aim) / frame, 0.0, 1.0);
    double probability = sigma / frame
        * (normalCdfIntegral((bound - aim) / sigma) - normalCdfIntegral((bound - aim - frame) / sigma));
    return std::clamp(probability, 0.0, 1.0);
}

void requireRange(double value, double low, double high, const char* name) {
    if (!(value >= low && value <= high))
        throw std::invalid_argument(std::string("Invalid micro timing ") + name + ": " + std::to_string(value));
}

} // namespace

void validateMicroTiming(const MicroTimingConfig& timing)
{
    requireRange(timing.fps, 20, 1000, "fps");
    requireRange(timing.hitSigmaMs, 0, 1000, "hit_sigma_ms");
    requireRange(timing.hitBiasMs, -1000, 1000, "hit_bias_ms");
    if (timing.successRate.has_value()) requireRange(*timing.successRate, 0, 1, "success_rate");
}

ChartScorer::ChartScorer(Chart chart, int playLevel, const MicroTimingConfig& timing, double autoScoreCoefficient)
{
    validateMicroTiming(timing);
    if (chart.notes.empty()) throw ChartError(ChartError::parseFailed, "Chart has no notes");
    // 客户端的技能队列只有六个
    if (chart.skillTimes.size() > LIVE_SKILL_SLOT_COUNT) chart.skillTimes.resize(LIVE_SKILL_SLOT_COUNT);

    this->levelFactor = f32::add(f32::mul(static_cast<float>(playLevel - 5), 0.005f), 1.0f);
    for (const auto& note : chart.notes) this->weightSum = f32::add(this->weightSum, note.weight());
    this->scorePerWeight = static_cast<double>(this->levelFactor) / this->weightSum;

    const double nominalDelay = 0.5 / timing.fps;
    std::vector<std::uint8_t> slotMasks;
    std::vector<float> comboFactors;
    std::vector<bool> inFever;
    std::map<std::tuple<std::uint8_t, float, float>, std::uint16_t> classIds;
    for (std::size_t i = 0; i < chart.notes.size(); ++i) {
        const auto& note = chart.notes[i];
        const double settle = note.time + nominalDelay;
        std::uint8_t mask = 0;
        for (std::size_t k = 0; k < chart.skillTimes.size(); ++k)
            if (chart.skillTimes[k] <= settle && settle < chart.skillTimes[k] + skillDuration) mask |= 1u << k;
        bool fever = std::any_of(chart.fevers.begin(), chart.fevers.end(),
            [&](const ChartFever& it) { return it.start <= settle && settle < it.end; });
        // combo tick先计分后加combo，其余note相反
        int combo = static_cast<int>(i) + (note.category == ChartNoteCategory::comboTick ? 0 : 1);
        float comboFactor = comboFactorOf(combo);
        slotMasks.push_back(mask);
        comboFactors.push_back(comboFactor);
        inFever.push_back(fever);

        auto [it, inserted] = classIds.try_emplace(
            std::tuple(mask, note.weight(), comboFactor), static_cast<std::uint16_t>(this->noteClasses.size()));
        if (inserted) this->noteClasses.push_back({mask, note.weight(), comboFactor});
        this->noteClassIds.push_back(it->second);

        const double rawShare = this->scorePerWeight * note.weight();
        const double share = rawShare * comboFactor;
        auto& c = this->coefficients;
        c.base += share;
        // 自动live不累积combo
        c.autoBase += rawShare * autoScoreCoefficient;
        if (fever) c.fever += share;
        for (int k = 0; k < LIVE_SKILL_SLOT_COUNT; ++k) {
            if (!(mask >> k & 1)) continue;
            c.solo[k] += share;
            c.multi[k] += fever ? share * feverScoreFactor : share;
            c.autoLive[k] += rawShare * autoScoreCoefficient;
        }
    }
    findMicroPoints(chart, timing, slotMasks, comboFactors, inFever);
}

void ChartScorer::findMicroPoints(
    const Chart& chart, const MicroTimingConfig& timing, const std::vector<std::uint8_t>& slotMasks,
    const std::vector<float>& comboFactors, const std::vector<bool>& inFever)
{
    const double frame = 1.0 / timing.fps;
    for (std::size_t i = 0; i < chart.notes.size(); ++i) {
        const auto& note = chart.notes[i];
        if (slotMasks[i] != 0) continue;
        const auto range = perfectSettleRange(note);
        if (!range.has_value()) continue;
        const auto [rangeEarliest, rangeLatest] = *range;
        for (std::size_t k = 0; k < chart.skillTimes.size(); ++k) {
            const double start = static_cast<double>(chart.skillTimes[k]) - note.time;
            const double earliest = std::max(rangeEarliest, start);
            const double latest = std::min(rangeLatest, start + skillDuration);
            // 有效范围不足一帧时，再准也不能保证成功
            if (latest - earliest < frame) continue;
            ChartMicroPoint point{};
            point.time = note.time;
            point.noteType = noteTypeName(note);
            point.critical = note.critical;
            point.skillSlot = static_cast<int>(k);
            const double aim = (earliest + latest - frame) / 2;
            point.aimMs = aim * 1000;
            point.earliestMs = earliest * 1000;
            point.latestMs = latest * 1000;
            if (timing.successRate.has_value()) {
                point.successRate = *timing.successRate;
            } else {
                const double center = aim + timing.hitBiasMs / 1000;
                const double sigma = timing.hitSigmaMs / 1000;
                point.successRate = std::max(0.0, settleBeforeProbability(latest, center, sigma, frame)
                    - settleBeforeProbability(earliest, center, sigma, frame));
            }
            point.skillScore = this->scorePerWeight * note.weight() * comboFactors[i];
            point.skillScoreMulti = inFever[i] ? point.skillScore * feverScoreFactor : point.skillScore;
            this->microExpected[k] += point.skillScore * point.successRate;
            this->microExpectedMulti[k] += point.skillScoreMulti * point.successRate;
            this->microAll[k] += point.skillScore;
            this->microAllMulti[k] += point.skillScoreMulti;
            this->microPoints.push_back(point);
            break;
        }
    }
}

MusicMeta ChartScorer::applyTo(const MusicMeta& musicMeta, MicroGain microGain) const
{
    MusicMeta result = musicMeta;
    const auto& c = this->coefficients;
    result.base_score = c.base;
    result.base_score_auto = c.autoBase;
    result.fever_score = c.fever;
    result.skill_score_solo.assign(c.solo.begin(), c.solo.end());
    result.skill_score_multi.assign(c.multi.begin(), c.multi.end());
    result.skill_score_auto.assign(c.autoLive.begin(), c.autoLive.end());
    if (microGain != MicroGain::None) {
        const bool all = microGain == MicroGain::All;
        for (int k = 0; k < LIVE_SKILL_SLOT_COUNT; ++k) {
            result.skill_score_solo[k] += (all ? this->microAll : this->microExpected)[k];
            result.skill_score_multi[k] += (all ? this->microAllMulti : this->microExpectedMulti)[k];
        }
    }
    return result;
}

int ChartScorer::getSoloScore(int power, const SkillScoreUps& scoreUps) const
{
    const float baseTotal = std::floor(f32::mul(this->levelFactor, static_cast<float>(4.0 * power)));
    const float baseNote = f32::div(baseTotal, this->weightSum);
    std::array<float, LIVE_SKILL_SLOT_COUNT> rates{};
    for (int k = 0; k < LIVE_SKILL_SLOT_COUNT; ++k) rates[k] = static_cast<float>(scoreUps[k] / 100.0);

    static thread_local std::vector<float> noteScores;
    noteScores.clear();
    for (const auto& noteClass : this->noteClasses) {
        float skillFactor = 1.0f;
        for (int k = 0; k < LIVE_SKILL_SLOT_COUNT; ++k)
            if (noteClass.slotMask >> k & 1) skillFactor = f32::add(skillFactor, rates[k]);
        float factor = f32::mul(f32::mul(skillFactor, noteClass.weight), noteClass.comboFactor);
        noteScores.push_back(std::max(f32::mul(factor, baseNote), 1.0f));
    }
    float total = 0;
    for (auto id : this->noteClassIds) total = f32::add(total, noteScores[id]);
    return static_cast<int>(std::min(static_cast<double>(total), 2147483000.0));
}

double ChartScorer::getSoloMicroGain(int power, const SkillScoreUps& scoreUps, MicroGain microGain) const
{
    if (microGain == MicroGain::None) return 0;
    const auto& gains = microGain == MicroGain::All ? this->microAll : this->microExpected;
    double rate = 0;
    for (int k = 0; k < LIVE_SKILL_SLOT_COUNT; ++k) rate += gains[k] * scoreUps[k] / 100.0;
    return rate * power * 4;
}

std::shared_ptr<const ChartScorer> loadChartScorer(
    const MasterData& masterData, int musicId, int musicDiff, std::string_view chartText,
    const MicroTimingConfig& timing, double autoScoreCoefficient)
{
    const auto& difficulties = masterData.musicDifficulties;
    auto difficulty = std::find_if(difficulties.begin(), difficulties.end(), [&](const MusicDifficulty& it) {
        return it.musicId == musicId && it.musicDifficulty == musicDiff;
    });
    if (difficulty == difficulties.end())
        throw ChartError(ChartError::musicNotFound,
            "Music difficulty not found in master data for musicId " + std::to_string(musicId));
    auto chart = parseSusChart(chartText);
    if (difficulty->totalNoteCount > 0 && chart.notes.size() != static_cast<std::size_t>(difficulty->totalNoteCount))
        throw ChartError(ChartError::noteCountMismatch,
            "Chart does not match the music: it has " + std::to_string(chart.notes.size())
            + " notes, master data has " + std::to_string(difficulty->totalNoteCount));
    return std::make_shared<const ChartScorer>(std::move(chart), difficulty->playLevel, timing, autoScoreCoefficient);
}
