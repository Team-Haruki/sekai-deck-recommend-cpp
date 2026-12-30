#ifndef CHART_SCORER_H
#define CHART_SCORER_H

#include "common/music-meta.h"
#include "live-score/chart-parser.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class MasterData;

constexpr int LIVE_SKILL_SLOT_COUNT = 6;    // 五名成员各一次，最后由队长再发动一次

constexpr double DEFAULT_AUTO_SCORE_COEFFICIENT = 0.7;  // 自动live的判定系数

using SkillScoreUps = std::array<double, LIVE_SKILL_SLOT_COUNT>;    // 各技能事件的加分（百分数）

// 微操：有意提前或延后打击，让note落进技能窗结算。打击时刻的误差服从正态分布，
// 结算发生在打击之后的第一帧
struct MicroTimingConfig {
    double fps = 120;                               // 游戏实际帧率
    double hitSigmaMs = 13;                         // 打击的随机抖动（标准差）
    double hitBiasMs = 0;                           // 瞄准后仍有的系统偏差，负数为偏早
    std::optional<double> successRate = std::nullopt;   // 所有微操点的成功率；指定后不再按上面三项估算
};

// 参数超出范围时抛std::invalid_argument
void validateMicroTiming(const MicroTimingConfig& timing);

// 计分时如何计入微操收益
enum class MicroGain {
    None,       // 不计
    Expected,   // 按成功率的期望值
    All,        // 全部成功
};

struct ChartMicroPoint {
    float time = 0;             // note的谱面时刻（秒）
    const char* noteType = "";  // 与主数据ingameNoteType同名，不含critical后缀
    bool critical = false;
    int skillSlot = 0;          // 落进第几个技能窗（从0开始）
    double aimMs = 0;           // 瞄准的打击时刻，相对note，负数为提前
    double earliestMs = 0;      // 结算时刻的有效范围[earliest, latest)，相对note
    double latestMs = 0;
    double successRate = 0;
    double skillScore = 0;      // 成功时对该技能的分数系数的增量，与MusicMeta::skill_score_solo同单位
    double skillScoreMulti = 0; // 同上，Fever期间的note按1.5倍计
};

/**
 * 按客户端的规则给一张谱面计分，全部note按Perfect计算。
 * 没有微操时，note按"谱面时刻之后半帧"结算，即打击后第一帧的平均位置。
 */
class ChartScorer {
public:
    ChartScorer(
        Chart chart, int playLevel, const MicroTimingConfig& timing = {},
        double autoScoreCoefficient = DEFAULT_AUTO_SCORE_COEFFICIENT
    );

    /**
     * 用谱面算出的系数替换上游歌曲数据里的分数系数，歌曲时长、活动系数等保持不变。
     * 分数对综合力和各技能加分是线性的，与逐颗计分只差binary32累加的舍入（十几分以内）
     */
    MusicMeta applyTo(const MusicMeta& musicMeta, MicroGain microGain = MicroGain::None) const;

    /**
     * 单人live逐颗计分，与客户端逐分一致
     * @param power 综合力
     * @param scoreUps 依次发动的技能的加分
     */
    int getSoloScore(int power, const SkillScoreUps& scoreUps) const;

    // 微操带来的单人live分数增量
    double getSoloMicroGain(int power, const SkillScoreUps& scoreUps, MicroGain microGain) const;

    const std::vector<ChartMicroPoint>& getMicroPoints() const { return microPoints; }

private:
    struct Coefficients {
        double base = 0;
        double fever = 0;
        double autoBase = 0;
        SkillScoreUps solo{};
        SkillScoreUps multi{};
        SkillScoreUps autoLive{};
    };

    // 结算倍率相同的note归为一类：(技能窗组合, 权重, combo档)
    struct NoteClass {
        std::uint8_t slotMask = 0;
        float weight = 0;
        float comboFactor = 1;
    };

    void findMicroPoints(const Chart& chart, const MicroTimingConfig& timing, const std::vector<std::uint8_t>& slotMasks,
                         const std::vector<float>& comboFactors, const std::vector<bool>& inFever);

    float levelFactor = 1;
    float weightSum = 0;
    double scorePerWeight = 0;      // 综合力为1、倍率为1时，单位权重的分数占比
    Coefficients coefficients;
    std::vector<NoteClass> noteClasses;
    std::vector<std::uint16_t> noteClassIds;    // 按结算顺序
    std::vector<ChartMicroPoint> microPoints;
    SkillScoreUps microExpected{};
    SkillScoreUps microExpectedMulti{};
    SkillScoreUps microAll{};
    SkillScoreUps microAllMulti{};
};

/**
 * 解析谱面并按主数据里的歌曲等级计分。
 * 谱面格式错误、主数据没有这首歌、或note数与主数据不符（多半是传错了谱面）时抛std::invalid_argument
 * @param autoScoreCoefficient 自动live的判定系数，限时活动期间会高于默认值
 */
std::shared_ptr<const ChartScorer> loadChartScorer(
    const MasterData& masterData, int musicId, int musicDiff, std::string_view chartText,
    const MicroTimingConfig& timing = {}, double autoScoreCoefficient = DEFAULT_AUTO_SCORE_COEFFICIENT
);

#endif // CHART_SCORER_H
