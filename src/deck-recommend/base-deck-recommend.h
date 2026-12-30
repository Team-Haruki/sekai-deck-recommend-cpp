#ifndef BASE_DECK_RECOMMEND_H
#define BASE_DECK_RECOMMEND_H

#include "deck-recommend/deck-result-update.h"
#include "deck-information/deck-calculator.h"
#include "card-information/card-calculator.h"
#include "live-score/chart-scorer.h"
#include "live-score/live-calculator.h"
#include "area-item-information/area-item-service.h"
#include <algorithm>
#include <limits>
#include <optional>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using Rng = std::mt19937_64;

enum class RecommendAlgorithm {
    DFS,
    SA,
    GA,
    DFS_GA,
    RL,
    XBB
};

struct DeckRecommendConfig {
    // 歌曲ID
    int musicId;
    // 歌曲难度
    int musicDiff;
    // 需要推荐的卡组数量（按分数高到低）
    int limit = 1; 
    // 限制人数（2-5、默认5）
    int member = 5; 
    // 超时时间
    int timeout_ms = std::numeric_limits<int>::max();
    // 卡牌设置
    std::unordered_map<int, CardConfig> cardConfig = {};
    // 单独卡牌设置
    std::unordered_map<int, CardConfig> singleCardConfig = {};
    // 支援卡牌设置
    bool supportMasterMax = false;
    bool supportSkillMax = false;

    // 箱活是否过滤掉其他组合成员
    bool filterOtherUnit = false; 

    // 推荐算法
    RecommendAlgorithm algorithm = RecommendAlgorithm::GA;

    // 推荐优化目标
    RecommendTarget target = RecommendTarget::Score;

    // 指定加成列表（目标为Bonus时）
    std::vector<int> bonusList = {};
    // 自定义混活加成角色（可选）
    std::optional<std::vector<int>> customBonusCharacterIds = std::nullopt;
    // 自定义混活加成属性（可选）
    std::optional<int> customBonusAttr = std::nullopt;
    // 自定义混活VS附属组合限制（可选）
    std::optional<std::unordered_map<int, int>> customBonusSupportUnits = std::nullopt;

    // 指定一定要包含的卡牌
    std::vector<int> fixedCards = {}; 

    // 指定从队长位开始的卡牌所属角色（队长后的顺序无所谓）
    std::vector<int> fixedCharacters = {};

    // 终章活动专用：指定队长角色
    std::optional<int> forcedLeaderCharacterId = std::nullopt;

    // bfes花前技能选择策略
    SkillReferenceChooseStrategy skillReferenceChooseStrategy = SkillReferenceChooseStrategy::Average;

    // 是否保持bfes花前花后状态
    bool keepAfterTrainingState = false;

    // 多组合加成（区域道具multi_unit效果）判定方式
    MultiUnitBonusEvaluation multiUnitBonusEvaluation = MultiUnitBonusEvaluation::ByDeck;

    // 指定协力队友实效
    std::optional<int> multiTeammateScoreUp = std::nullopt;
    // 指定协力队友综合力
    std::optional<int> multiTeammatePower = std::nullopt;

    // 是否总是将技能加分最高的换到队长（即使指定了固定卡牌）
    bool bestSkillAsLeader = true;

    // 实效下限
    double multiScoreUpLowerBound = 0.0;

    // 技能顺序类型
    LiveSkillOrder liveSkillOrder = LiveSkillOrder::best;
    // 指定技能顺序，从0开始（只在liveSkillOrder为specific时有效）
    std::optional<std::vector<int>> specificSkillOrder = std::nullopt;

    // 谱面计分：指定后分数系数由谱面算出，不再用歌曲数据里的（Mysekai目标无效）
    std::shared_ptr<const ChartScorer> chartScorer = nullptr;
    // 是否把微操的期望收益计入分数（需要chartScorer，自动live无效）
    bool microTiming = false;

    // 模拟退火参数
    int saRunCount = 20; // 运行次数
    int saSeed = -1; // 随机数种子 -1 代表使用当前时间
    int saMaxIter = 1000000; // 最大迭代次数
    int saMaxIterNoImprove = 10000; // 最大无改进迭代次数
    int saMaxTimeMs = 200; // 最大运行时间
    double saStartTemperature = 1e8; // 初始温度
    double saCoolingRate = 0.999; // 冷却速率
    bool saDebug = false; // 是否输出调试信息

    // 遗传算法参数
    int gaSeed = -1;
    bool gaDebug = false;
    int gaMaxIter = 1000000; // 最大迭代次数
    int gaMaxIterNoImprove = 5; // 最大无改进迭代次数
    int gaPopSize = 10000; // 种群大小
    int gaParentSize = 1000; // 父代数量
    int gaEliteSize = 0; // 精英数量
    double gaCrossoverRate = 1.0; // 交叉率
    double gaBaseMutationRate = 0.1; // 基础变异率
    double gaNoImproveIterToMutationRate = 0.02; // 无改进迭代次数转换为变异率的比例
};


struct BestPermutationResult {
    std::optional<RecommendDeck> bestDeck = std::nullopt;
    double maxTargetValue = 0.0;
    double maxMultiLiveScoreUp = 0.0;
};

struct DfsScoreUpperBoundContext {
    MusicMeta musicMeta;
};

// DFS递归中不变的预计算数据：固定角色约束和用于上界估计的预排序数据，
// 在搜索入口构建一次，避免每个递归结点重复构建/排序
struct DfsSearchContext {
    std::vector<int> remainingFixedCharacters;
    // 挑战live（角色可重复上场）：按卡降序，逐卡取top-k
    std::vector<const CardDetail*> byPowerDesc;
    std::vector<const CardDetail*> bySkillDesc;
    // 非挑战live：按角色最大值估上界（每角色最多上1张，比逐卡top-k更紧，且O(角色数)）
    bool useCharacterBounds = false;
    int characterCount = 0;
    std::array<int, 32> charPowerOrder{};    // 角色ID，按该角色最大综合力降序
    std::array<int, 32> charPowerVals{};
    std::array<int, 32> charSkillOrder{};    // 角色ID，按该角色最大技能降序
    std::array<double, 32> charSkillVals{};
    // 活动加成上界数据：让上界直接过scoreFunc换算到活动PT量级后与targetValue比较
    //（live分数量级的上界对活动卡组永远高于PT量级的阈值，剪枝不会生效）
    bool useEventPointBound = false;
    std::array<int, 32> charBonusOrder{};    // 角色ID，按该角色最大活动加成降序
    std::array<double, 32> charBonusVals{};
    double supportDeckBonusUpperBound = 0.0;
    double diffAttrBonusUpperBound = 0.0;
};

inline std::vector<int> resolveRequiredCharacters(
    const DeckRecommendConfig& config,
    bool isWorldBloomFinale = false,
    int specialCharacterId = 0
) {
    std::vector<int> requiredCharacters = config.fixedCharacters;
    std::optional<int> leaderCharacterId = std::nullopt;
    if (isWorldBloomFinale && config.forcedLeaderCharacterId.has_value()) {
        leaderCharacterId = config.forcedLeaderCharacterId.value();
    } else if (isWorldBloomFinale && specialCharacterId > 0) {
        leaderCharacterId = specialCharacterId;
    }
    if (leaderCharacterId.has_value()) {
        requiredCharacters.erase(
            std::remove(requiredCharacters.begin(), requiredCharacters.end(), leaderCharacterId.value()),
            requiredCharacters.end()
        );
        requiredCharacters.insert(requiredCharacters.begin(), leaderCharacterId.value());
    }
    return requiredCharacters;
}

inline std::vector<int> resolveRemainingFixedCharacters(
    const DeckRecommendConfig& config,
    const std::vector<CardDetail>& fixedCards,
    bool isWorldBloomFinale = false,
    int specialCharacterId = 0
) {
    std::unordered_set<int> fixedCardCharacters{};
    for (const auto& card : fixedCards) {
        fixedCardCharacters.insert(card.characterId);
    }

    std::vector<int> remainingCharacters{};
    for (const auto& characterId : resolveRequiredCharacters(config, isWorldBloomFinale, specialCharacterId)) {
        if (!fixedCardCharacters.count(characterId)) {
            remainingCharacters.push_back(characterId);
        }
    }
    return remainingCharacters;
}

inline std::optional<int> resolveLeaderCharacterId(
    const DeckRecommendConfig& config,
    bool isWorldBloomFinale = false,
    int specialCharacterId = 0
) {
    if (isWorldBloomFinale && config.forcedLeaderCharacterId.has_value()) {
        return config.forcedLeaderCharacterId;
    }
    if (isWorldBloomFinale && specialCharacterId > 0) {
        return specialCharacterId;
    }
    if (!config.fixedCharacters.empty()) {
        return config.fixedCharacters.front();
    }
    return std::nullopt;
}
  

// 由live分数换算活动PT；为空时目标就是live分数
using LiveScoreToPoint = std::function<int(const DeckDetail&, double eventRate, int liveScore)>;

class BaseDeckRecommend {

    DataProvider dataProvider;
    DeckCalculator deckCalculator;
    CardCalculator cardCalculator;
    LiveCalculator liveCalculator;
    AreaItemService areaItemService;

    // findBestCardsDFS的递归主体；searchContext由公开入口预计算
    void findBestCardsDFSImpl(
        int liveType,
        const DeckRecommendConfig& config,
        const std::vector<CardDetail>& cardDetails,
        std::map<int, std::vector<SupportDeckCard>>& supportCards,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int limit,
        bool isChallengeLive,
        int member,
        int honorBonus,
        std::optional<int> eventType,
        std::optional<int> eventId,
        const std::vector<CardDetail>& fixedCards,
        const DfsScoreUpperBoundContext* scoreUpperBoundContext,
        const DfsSearchContext& searchContext
    );

    // 组卡搜索；musicMeta为搜索使用的分数系数
    std::vector<RecommendDeck> searchHighScoreDeck(
        const std::vector<UserCard>& userCards,
        const ScoreFunction& scoreFunc,
        const DeckRecommendConfig& config,
        int liveType,
        const EventConfig& eventConfig,
        const MusicMeta& musicMeta
    );

public:

    BaseDeckRecommend(DataProvider dataProvider)
        : dataProvider(dataProvider),
          deckCalculator(dataProvider),
          cardCalculator(dataProvider),
          liveCalculator(dataProvider),
          areaItemService(dataProvider) {}

    // 计算第一位+后几位顺序无关的哈希值
    uint64_t calcDeckHash(const std::vector<const CardDetail*>& deck);

    /**
     * 获取卡组的最佳排列并计算分数，返回可能用到的最优推荐卡组信息
     * 由于组卡参数限制导致卡组无效时返回nullopt
     */
    BestPermutationResult getBestPermutation(
        DeckCalculator& deckCalculator,
        const std::vector<const CardDetail*> &deckCards,
        std::map<int, std::vector<SupportDeckCard>>& supportCards,
        const std::function<Score(const DeckDetail &)> &scoreFunc,
        int honorBonus,
        std::optional<int> eventType,
        std::optional<int> eventId,
        int liveType,
        const DeckRecommendConfig& config
    ) const;

    /**
     * 使用递归寻找最佳卡组
     * 栈深度不超过member+1层
     * 复杂度O(n^member)，带大量剪枝
     * （按分数高到低排序）
     * @param cardDetails 参与计算的卡牌
     * @param supportCards 每个对应角色的排序后的支援队伍卡牌
     * @param scoreFunc 获得分数的公式
     * @param dfsInfo DFS信息
     * @param limit 需要推荐的卡组数量（按分数高到低）
     * @param isChallengeLive 是否挑战Live（人员可重复）
     * @param member 人数限制（2-5、默认5）
     * @param honorBonus 称号加成
     * @param eventType （可选）活动类型
     */
    void findBestCardsDFS(
        int liveType,
        const DeckRecommendConfig& config,
        const std::vector<CardDetail>& cardDetails,
        std::map<int, std::vector<SupportDeckCard>>& supportCards,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int limit = 1,
        bool isChallengeLive = false,
        int member = 5,
        int honorBonus = 0,
        std::optional<int> eventType = std::nullopt,
        std::optional<int> eventId = std::nullopt,
        const std::vector<CardDetail>& fixedCards = {},
        const DfsScoreUpperBoundContext* scoreUpperBoundContext = nullptr
    );

    /**
     * 使用模拟退火寻找最佳卡组
     * （按分数高到低排序）
     * @param config 配置
     * @param cardDetails 参与计算的卡牌
     * @param supportCards 每个对应角色的排序后的支援队伍卡牌
     * @param scoreFunc 获得分数的公式
     * @param dfsInfo DFS信息
     * @param limit 需要推荐的卡组数量（按分数高到低）
     * @param isChallengeLive 是否挑战Live（人员可重复）
     * @param member 人数限制（2-5、默认5）
     * @param honorBonus 称号加成
     * @param eventType （可选）活动类型
     */
    void findBestCardsSA(
        int liveType,
        const DeckRecommendConfig& config,
        Rng& rng,
        const std::vector<CardDetail>& cardDetails,
        std::map<int, std::vector<SupportDeckCard>>& supportCards,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int limit = 1,
        bool isChallengeLive = false,
        int member = 5,
        int honorBonus = 0,
        std::optional<int> eventType = std::nullopt,
        std::optional<int> eventId = std::nullopt,
        const std::vector<CardDetail>& fixedCards = {}
    );

    /**
     * 使用遗传算法寻找最佳卡组
     * （按分数高到低排序）
     * @param config 配置
     * @param cardDetails 参与计算的卡牌
     * @param supportCards 每个对应角色的排序后的支援队伍卡牌
     * @param scoreFunc 获得分数的公式
     * @param dfsInfo DFS信息
     * @param limit 需要推荐的卡组数量（按分数高到低）
     * @param isChallengeLive 是否挑战Live（人员可重复）
     * @param member 人数限制（2-5、默认5）
     * @param honorBonus 称号加成
     * @param eventType （可选）活动类型
     */
    void findBestCardsGA(
        int liveType,
        const DeckRecommendConfig& config,
        Rng& rng,
        const std::vector<CardDetail>& cardDetails,
        std::map<int, std::vector<SupportDeckCard>>& supportCards,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int limit = 1,
        bool isChallengeLive = false,
        int member = 5,
        int honorBonus = 0,
        std::optional<int> eventType = std::nullopt,
        std::optional<int> eventId = std::nullopt,
        const std::vector<CardDetail>& fixedCards = {},
        const std::vector<std::vector<const CardDetail*>>* seedDecks = nullptr
    );

    /**
     * 使用XBB（上下文松弛的精确分支定界）寻找最佳卡组
     * 叶子用getBestPermutation精确评估，未超时时结果为精确Top-K（与第K名同值的卡组不保证取舍）
     * （按分数高到低排序）
     * @param cardDetails 参与计算的卡牌
     * @param supportCards 每个对应角色的排序后的支援队伍卡牌
     * @param scoreFunc 获得分数的公式
     * @param dfsInfo 结果与超时信息
     * @param honorBonus 称号加成
     * @param eventConfig 活动设置
     * @param musicMeta 歌曲信息
     * @param fixedCards 固定卡牌
     */
    void findBestCardsXBB(
        int liveType,
        const DeckRecommendConfig& config,
        const std::vector<CardDetail>& cardDetails,
        std::map<int, std::vector<SupportDeckCard>>& supportCards,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int honorBonus,
        const EventConfig& eventConfig,
        const MusicMeta& musicMeta,
        const std::vector<CardDetail>& fixedCards
    );

    /**
     * 使用递归寻找指定非WL活动加成卡组
     * @param cardDetails 参与计算的卡牌
     * @param scoreFunc 获得分数的公式
     * @param dfsInfo DFS信息
     * @param limit 需要推荐的卡组数量
     * @param member 人数限制（2-5、默认5）
     * @param eventType （可选）活动类型
     */
    void findTargetBonusCardsDFS(
        int liveType,
        const DeckRecommendConfig& config,
        const std::vector<CardDetail>& cardDetails,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int limit = 1,
        int member = 5,
        std::optional<int> eventType = std::nullopt,
        std::optional<int> eventId = std::nullopt
    );

    /**
     * 使用递归寻找指定WL活动加成卡组
     * @param cardDetails 参与计算的卡牌
     * @param scoreFunc 获得分数的公式
     * @param dfsInfo DFS信息
     * @param limit 需要推荐的卡组数量
     * @param member 人数限制（2-5、默认5）
     * @param eventType （可选）活动类型
     */
    void findWorldBloomTargetBonusCardsDFS(
        int liveType,
        const DeckRecommendConfig& config,
        const std::vector<CardDetail>& cardDetails,
        const std::function<Score(const DeckDetail&)>& scoreFunc,
        RecommendCalcInfo& dfsInfo,
        int limit = 1,
        int member = 5,
        std::optional<int> eventType = std::nullopt,
        std::optional<int> eventId = std::nullopt
    );

    /**
     * 推荐高分卡组
     * @param userCards 参与推荐的卡牌
     * @param scoreFunc 分数计算公式
     * @param musicMeta 歌曲信息
     * @param limit 需要推荐的卡组数量（按分数高到低）
     * @param member 限制人数（2-5、默认5）
     * @param cardConfig 卡牌设置
     * @param debugLog 测试日志处理函数
     * @param liveType Live类型
     * @param eventId 活动ID（如果要计算活动PT的话）
     * @param eventType 活动类型（如果要计算活动PT的话）
     * @param eventUnit 箱活的团队（用于把卡过滤到只剩该团队）
     * @param specialCharacterId 指定角色ID（如果要计算世界开花活动PT的话）
     * @param isChallengeLive 是否挑战Live（人员可重复）
     * @param liveScoreToPoint 由live分数换算活动PT，用于谱面精算后重新排序
     */
    std::vector<RecommendDeck> recommendHighScoreDeck(
        const std::vector<UserCard>& userCards,
        ScoreFunction scoreFunc,
        const DeckRecommendConfig& config,
        int liveType = 0,
        const EventConfig& eventConfig = {},
        const LiveScoreToPoint& liveScoreToPoint = nullptr
    );

};

#endif // BASE_DECK_RECOMMEND_H
