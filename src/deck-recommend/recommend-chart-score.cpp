#include "deck-recommend/base-deck-recommend.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

// 搜索按线性分数和平均顺序的PT排序，逐颗计分、逐顺序算PT后名次会有小幅变动，多取一些候选再截断
constexpr int CHART_RERANK_EXTRA_DECKS = 50;

// 一组技能顺序上的统计；顺序等概率
struct OrderStats {
    double sum = 0;
    double min = std::numeric_limits<double>::max();
    double max = std::numeric_limits<double>::lowest();
    int count = 0;

    void add(double value) {
        sum += value;
        min = std::min(min, value);
        max = std::max(max, value);
        ++count;
    }

    double pick(LiveSkillOrder order) const {
        if (order == LiveSkillOrder::best) return max;
        if (order == LiveSkillOrder::worst) return min;
        return sum / count;
    }
};

int roundScore(double value) { return saturatingInt(std::round(value)); }

} // namespace

std::vector<RecommendDeck> BaseDeckRecommend::recommendHighScoreDeck(
    const std::vector<UserCard> &userCards,
    ScoreFunction scoreFunc,
    const DeckRecommendConfig &config,
    int liveType,
    const EventConfig &eventConfig,
    const LiveScoreToPoint &liveScoreToPoint)
{
    const auto musicMeta = this->liveCalculator.getMusicMeta(config.musicId, config.musicDiff);
    if (!config.chartScorer || config.target == RecommendTarget::Mysekai)
        return this->searchHighScoreDeck(userCards, scoreFunc, config, liveType, eventConfig, musicMeta);

    const auto& scorer = *config.chartScorer;
    const bool isAuto = Enums::LiveType::isAuto(liveType);
    const bool micro = config.microTiming && !isAuto;
    // 多人live的队友数据本来就是估计值，自动live没有逐颗核对过，都用线性系数即可
    const bool perNote = !isAuto && !Enums::LiveType::isMulti(liveType);
    const bool rerank = perNote && config.target == RecommendTarget::Score;

    auto searchConfig = config;
    if (rerank) searchConfig.limit = config.limit + CHART_RERANK_EXTRA_DECKS;
    auto decks = this->searchHighScoreDeck(
        userCards, scoreFunc, searchConfig, liveType, eventConfig,
        scorer.applyTo(musicMeta, micro ? MicroGain::Expected : MicroGain::None)
    );

    if (!perNote) {
        const auto exactMeta = scorer.applyTo(musicMeta);
        const auto microMeta = scorer.applyTo(musicMeta, MicroGain::All);
        for (auto& deck : decks) {
            auto linearScore = [&](const MusicMeta& meta, LiveSkillOrder order) {
                return this->liveCalculator.getLiveScoreByDeck(
                    deck, meta, liveType, order, config.specificSkillOrder,
                    config.multiTeammateScoreUp, config.multiTeammatePower
                );
            };
            const bool specific = config.liveSkillOrder == LiveSkillOrder::specific;
            ChartScoreDetail detail{};
            detail.score = linearScore(exactMeta, config.liveSkillOrder);
            detail.scoreMin = specific ? detail.score : linearScore(exactMeta, LiveSkillOrder::worst);
            detail.scoreMax = specific ? detail.score : linearScore(exactMeta, LiveSkillOrder::best);
            if (micro) {
                detail.microScore = deck.liveScore;
                detail.microScoreMax = linearScore(microMeta, config.liveSkillOrder);
            }
            deck.chartScore = detail;
        }
        return decks;
    }

    std::vector<int> specificOrder{};
    if (config.liveSkillOrder == LiveSkillOrder::specific && config.specificSkillOrder.has_value())
        specificOrder = *config.specificSkillOrder;
    for (auto& deck : decks) {
        SkillScoreUps scoreUps{};
        const int cardCount = static_cast<int>(deck.cards.size());
        for (int i = 0; i < cardCount; ++i) {
            const int index = specificOrder.empty() ? i : specificOrder.at(i);
            scoreUps[i] = deck.cards.at(index).skill.scoreUp;
        }
        scoreUps.back() = deck.cards.front().skill.scoreUp;

        OrderStats exact{}, expected{}, all{}, point{};
        const int power = deck.power.total;
        auto evaluate = [&] {
            const double score = scorer.getSoloScore(power, scoreUps);
            const double microScore = score + (micro ? scorer.getSoloMicroGain(power, scoreUps, MicroGain::Expected) : 0);
            exact.add(score);
            expected.add(microScore);
            if (micro) all.add(score + scorer.getSoloMicroGain(power, scoreUps, MicroGain::All));
            if (liveScoreToPoint) point.add(liveScoreToPoint(deck, musicMeta.event_rate, saturatingInt(microScore)));
        };
        if (config.liveSkillOrder == LiveSkillOrder::specific) {
            evaluate();
        } else {
            // 相同加分的技能互换后分数不变，只枚举不同的排列，每种仍是等概率
            const auto last = scoreUps.begin() + cardCount;
            std::sort(scoreUps.begin(), last);
            do evaluate(); while (std::next_permutation(scoreUps.begin(), last));
        }

        ChartScoreDetail detail{};
        detail.score = roundScore(exact.pick(config.liveSkillOrder));
        detail.scoreMin = roundScore(exact.min);
        detail.scoreMax = roundScore(exact.max);
        if (micro) {
            detail.microScore = roundScore(expected.pick(config.liveSkillOrder));
            detail.microScoreMax = roundScore(all.pick(config.liveSkillOrder));
        }
        deck.chartScore = detail;
        deck.liveScore = roundScore(expected.pick(config.liveSkillOrder));
        const double target = liveScoreToPoint ? point.pick(config.liveSkillOrder) : expected.pick(config.liveSkillOrder);
        deck.score = roundScore(target);
        // PT随分数阶梯变化，平均顺序下按各顺序PT的平均值（保留小数）排序
        if (rerank) deck.targetValue = target + deck.liveScore / SCORE_MAX;
    }
    if (rerank) {
        std::stable_sort(decks.begin(), decks.end(), std::greater<>());
        if (decks.size() > static_cast<std::size_t>(config.limit)) decks.resize(config.limit);
    }
    return decks;
}
