#include "card-information/card-calculator.h"
#include "card-calculator.h"

#include "common/parallel-utils.h"

#include <algorithm>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

std::string enumNameOrValue(EnumMap map, int value) {
    try {
        return "'" + mappedEnumToString(map, value) + "'";
    } catch (const std::exception&) {
        return std::to_string(value);
    }
}

// 组卡热路径按角色ID/组合/属性直接下标定长数组，越界值必须拦下。
// 返回不支持的原因；空串表示支持。游戏新增角色/组合/属性时只跳过这些卡，不让整个请求失败
std::string unsupportedCardReason(const Card& card, const std::vector<int>& units) {
    if (card.characterId < 1 || card.characterId > CHARACTER_ID_MAX)
        return "characterId " + std::to_string(card.characterId) + " (expected 1-" + std::to_string(CHARACTER_ID_MAX) + ")";
    // 只接受已知的组合/属性：未知字符串的枚举值取决于映射顺序，可能超出定长数组
    const auto& knownUnits = Enums::Unit::specificUnits;
    for (int unit : units) {
        if (unit < 0 || unit >= UNIT_MAX
         || std::find(knownUnits.begin(), knownUnits.end(), unit) == knownUnits.end())
            return "unit " + enumNameOrValue(EnumMap::unit, unit);
    }
    const auto& knownAttrs = Enums::Attr::specificAttrs;
    if (card.attr < 0 || card.attr >= ATTR_ENUM_MAX
     || std::find(knownAttrs.begin(), knownAttrs.end(), card.attr) == knownAttrs.end())
        return "attr " + enumNameOrValue(EnumMap::attr, card.attr);
    return {};
}

void warnUnsupportedCardOnce(const Card& card, const std::string& reason) {
    static std::atomic<bool> warned{false};
    if (!warned.exchange(true))
        std::cerr << "[sekai-deck-recommend-cpp] warning: skipping card " << card.id << " with unsupported "
                  << reason << " (further unsupported cards are skipped silently)" << std::endl;
}

}  // namespace

std::optional<CardDetail> CardCalculator::getCardDetail(
    const UserCard& userCard,
    const std::vector<AreaItemLevel>& userAreaItemLevels,
    const std::unordered_map<int, CardConfig>& config,
    const std::unordered_map<int, CardConfig>& singleCardConfig,
    const std::optional<EventConfig>& eventConfig,
    bool hasCanvasBonus,
    const std::vector<MysekaiGateBonus>& userGateBonuses,
    std::optional<double> scoreUpLimit,
    const std::optional<std::vector<int>>& customBonusCharacterIds,
    const std::optional<int>& customBonusAttr,
    const std::optional<std::unordered_map<int, int>>& customBonusSupportUnits,
    MultiUnitBonusEvaluation multiUnitEval
)
{
    const Card* cardPtr = this->dataProvider.masterData->findCardById(userCard.cardId);
    if (cardPtr == nullptr) {
        std::cerr << "[warning] card id " << userCard.cardId << " appears in user data but not in master data." << std::endl;
        return std::nullopt;
    }
    const Card& card = *cardPtr;

    CardConfig cfg{};
    // 单独卡配置覆盖稀有度卡配置
    if (singleCardConfig.count(card.id))
        cfg = singleCardConfig.at(card.id);
    else if (config.count(card.cardRarityType))
        cfg = config.at(card.cardRarityType);
    
    // 判断禁用
    if (cfg.disable)
        return std::nullopt;

    // 判断强制使用画布
    hasCanvasBonus |= cfg.canvas;

    auto userCard0 = this->cardService.applyCardConfig(userCard, card, cfg);
    auto units = this->cardService.getCardUnits(card);
    if (auto reason = unsupportedCardReason(card, units); !reason.empty()) {
        warnUnsupportedCardOnce(card, reason);
        return std::nullopt;
    }
    auto skill = this->skillCalculator.getCardSkill(userCard0, card, scoreUpLimit);
    std::vector<DeckCardPowerDetail> multiUnitPower{};
    auto power = this->powerCalculator.getCardPower(
        userCard0, card, units, userAreaItemLevels, hasCanvasBonus, userGateBonuses,
        eventConfig.has_value() ? eventConfig->mysekaiFixtureLimit : std::nullopt,
        multiUnitEval == MultiUnitBonusEvaluation::ForceOff ? nullptr : &multiUnitPower
    );

    CardEventBonusInfo eventBonus{};
    if ((eventConfig && eventConfig->eventId != 0) || customBonusCharacterIds.has_value() || customBonusAttr.has_value()) {
        eventBonus = this->eventCalculator.getCardEventBonus(
            userCard0,
            eventConfig.has_value() ? eventConfig->eventId : 0,
            customBonusCharacterIds,
            customBonusAttr,
            customBonusSupportUnits
        );
    }

    // 支援加成延后到组卡前计算

    bool episode1Read = false;
    if (userCard0.episodes.size() > 0) 
        episode1Read = userCard0.episodes[0].scenarioStatus == Enums::ScenarioStatus::already_read;
    bool episode2Read = false;
    if (userCard0.episodes.size() > 1) 
        episode2Read = userCard0.episodes[1].scenarioStatus == Enums::ScenarioStatus::already_read;

    bool afterTraining = userCard0.specialTrainingStatus == Enums::SpecialTrainingStatus::done;

    return CardDetail{
        .cardId = card.id,
        .level = userCard0.level,
        .skillLevel = userCard0.skillLevel,
        .masterRank = userCard0.masterRank,
        .cardRarityType = card.cardRarityType,
        .characterId = card.characterId,
        .units = units,
        .attr = card.attr,
        .power = power,
        .skill = skill,
        .maxEventBonus = eventBonus.maxBonus,
        .minEventBonus = eventBonus.minBonus,
        .limitedEventBonus = eventBonus.limitedBonus,
        .leaderHonorEventBonus = eventBonus.leaderHonorBonus,
        .leaderLimitEventBonus = eventBonus.leaderLimitBonus,
        .supportDeckBonus = std::nullopt,
        .hasCanvasBonus = hasCanvasBonus,
        .episode1Read = episode1Read,
        .episode2Read = episode2Read,
        .afterTraining = afterTraining,
        .defaultImage = userCard0.defaultImage,
        .multiUnitPower = std::move(multiUnitPower)
    };
}

std::vector<CardDetail> CardCalculator::batchGetCardDetail(
    const std::vector<UserCard>& userCards,
    const std::unordered_map<int, CardConfig>& config,
    const std::unordered_map<int, CardConfig>& singleCardConfig,
    const std::optional<EventConfig>& eventConfig,
    const std::vector<AreaItemLevel>& areaItemLevels,
    std::optional<double> scoreUpLimit,
    const std::optional<std::vector<int>>& customBonusCharacterIds,
    const std::optional<int>& customBonusAttr,
    const std::optional<std::unordered_map<int, int>>& customBonusSupportUnits,
    MultiUnitBonusEvaluation multiUnitEval
)
{
    std::vector<CardDetail> ret{};
    ret.reserve(userCards.size());
    auto areaItemLevels0 = areaItemLevels.empty() ? this->areaItemService.getAreaItemLevels() : areaItemLevels;
    // 自定义世界专项加成
    auto userCanvasBonusCards = this->mysekaiService.getMysekaiCanvasBonusCards();
    auto userGateBonuses = this->mysekaiService.getMysekaiGateBonuses();
    // 每张卡的计算相互独立（各计算器无状态、masterdata只读），
    // 结果写入按下标预分配的槽位后顺序收集，与串行结果逐位一致
    std::vector<std::optional<CardDetail>> details(userCards.size());
    parallelFor(userCards.size(), [&](std::size_t i) {
        details[i] = this->getCardDetail(
            userCards[i], areaItemLevels0, config, singleCardConfig, eventConfig,
            userCanvasBonusCards.find(userCards[i].cardId) != userCanvasBonusCards.end(),
            userGateBonuses, scoreUpLimit, customBonusCharacterIds, customBonusAttr, customBonusSupportUnits,
            multiUnitEval
        );
    });
    for (auto& cardDetail : details) {
        if (cardDetail.has_value()) {
            // CardDetail结构体很大，移动而不是拷贝
            ret.push_back(std::move(cardDetail.value()));
        }
    }
    return ret;
}

bool CardCalculator::isCertainlyLessThan(
    const CardDetail &cardDetail0, 
    const CardDetail &cardDetail1,
    bool checkPower,
    bool checkSkill,
    bool checkEventBonus
)
{
    bool ret = true;
    if (checkPower)
        ret = (ret && cardDetail0.power.isCertainlyLessThan(cardDetail1.power));
    if (checkSkill)
        ret = (ret && cardDetail0.skill.isCertainlyLessThan(cardDetail1.skill));
    if (checkEventBonus)
        ret = (ret && (
            cardDetail0.maxEventBonus == std::nullopt
            || cardDetail1.minEventBonus == std::nullopt
            || cardDetail0.maxEventBonus.value() < cardDetail1.minEventBonus.value()
        ));
    return ret;
}

SupportDeckCard CardCalculator::getSupportDeckCard(
    const UserCard &card,
    int eventId,
    int specialCharacterId,
    bool masterMax,
    bool skillMax,
    bool requireSpecialUnitMatch
)
{
    int masterRank = card.masterRank;
    int skillLevel = card.skillLevel;
    if (masterMax || skillMax) {
        const Card* cardData = this->dataProvider.masterData->findCardById(card.cardId);
        if (cardData == nullptr) {
            throw ElementNoFoundError("Support Deck Card not found for cardId=" + std::to_string(card.cardId));
        }
        auto& cardRarities = dataProvider.masterData->cardRarities;
        const auto& cardRarity = findOrThrow(cardRarities, [&](const CardRarity& it) {
            return it.cardRarityType == cardData->cardRarityType;
        }, [&]() {
            return "Card rarity not found for cardRarityType=" + std::to_string(cardData->cardRarityType);
        });
        if (masterMax) {
            masterRank = 5;
        }
        if (skillMax) {
            skillLevel = cardRarity.maxSkillLevel;
        }
    }

    UserCard supportCard{};
    supportCard.cardId = card.cardId;
    supportCard.masterRank = masterRank;
    supportCard.skillLevel = skillLevel;
    auto bonus = this->bloomEventCalculator.getCardSupportDeckBonus(
        supportCard,
        eventId,
        specialCharacterId,
        requireSpecialUnitMatch
    );
    return SupportDeckCard{
        .cardId = card.cardId,
        .bonus = bonus.value_or(0.0),
        .skillLevel = skillLevel,
        .masterRank = masterRank,
        .level = card.level,
        .afterTraining = card.specialTrainingStatus == Enums::SpecialTrainingStatus::done,
        .defaultImage = card.defaultImage,
    };
}

std::array<SupportDeckCard, 27> CardCalculator::getSupportDeckCardForAllCharacters(
    const UserCard &card,
    int eventId,
    bool masterMax,
    bool skillMax,
    bool requireSpecialUnitMatch
)
{
    int masterRank = card.masterRank;
    int skillLevel = card.skillLevel;
    if (masterMax || skillMax) {
        const Card* cardData = this->dataProvider.masterData->findCardById(card.cardId);
        if (cardData == nullptr) {
            throw ElementNoFoundError("Support Deck Card not found for cardId=" + std::to_string(card.cardId));
        }
        auto& cardRarities = dataProvider.masterData->cardRarities;
        const auto& cardRarity = findOrThrow(cardRarities, [&](const CardRarity& it) {
            return it.cardRarityType == cardData->cardRarityType;
        }, [&]() {
            return "Card rarity not found for cardRarityType=" + std::to_string(cardData->cardRarityType);
        });
        if (masterMax) {
            masterRank = 5;
        }
        if (skillMax) {
            skillLevel = cardRarity.maxSkillLevel;
        }
    }

    UserCard supportCard{};
    supportCard.cardId = card.cardId;
    supportCard.masterRank = masterRank;
    supportCard.skillLevel = skillLevel;
    auto bonuses = this->bloomEventCalculator.getCardSupportDeckBonusForAllCharacters(
        supportCard,
        eventId,
        requireSpecialUnitMatch
    );
    std::array<SupportDeckCard, 27> result{};
    for (int characterId = 1; characterId <= 26; ++characterId) {
        result[characterId] = SupportDeckCard{
            .cardId = card.cardId,
            .bonus = bonuses[characterId].value_or(0.0),
            .skillLevel = skillLevel,
            .masterRank = masterRank,
            .level = card.level,
            .afterTraining = card.specialTrainingStatus == Enums::SpecialTrainingStatus::done,
            .defaultImage = card.defaultImage,
        };
    }
    return result;
}
