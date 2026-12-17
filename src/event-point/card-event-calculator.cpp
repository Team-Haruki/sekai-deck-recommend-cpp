#include "event-point/card-event-calculator.h"

#include <algorithm>
#include <unordered_set>

double CardEventCalculator::getEventDeckBonus(int eventId, const Card& card)
{
    // 该函数对每张用户卡调用一次，按eventId取索引避免全量线性扫描
    auto& eventDeckBonuses = this->dataProvider.masterData->eventDeckBonuses;
    double maxBonus = 0;

    for (const auto index : this->dataProvider.masterData->getEventDeckBonusIndices(eventId)) {
        const auto& it = eventDeckBonuses[index];
        if (it.cardAttr != Enums::Attr::null && it.cardAttr != card.attr) {
            continue;
        }

        if (it.gameCharacterUnitId == 0) {
            maxBonus = std::max(maxBonus, it.bonusRate);
            continue;
        }

        const auto& unit = this->dataProvider.masterData->getGameCharacterUnitById(it.gameCharacterUnitId);
        if (unit.gameCharacterId != card.characterId) {
            continue;
        }

        if (card.characterId < 21
         || card.supportUnit == unit.unit
         || card.supportUnit == Enums::Unit::none) {
            maxBonus = std::max(maxBonus, it.bonusRate);
        }
    }

    return maxBonus;
}

static double getCustomEventDeckBonus(
    const Card& card,
    const std::optional<std::vector<int>>& customBonusCharacterIds,
    const std::optional<int>& customBonusAttr,
    const std::optional<std::unordered_map<int, int>>& customBonusSupportUnits
) {
    if (!customBonusCharacterIds.has_value() && !customBonusAttr.has_value()) {
        return 0.0;
    }

    bool inCharacterList = false;
    if (customBonusCharacterIds.has_value()) {
        const auto& ids = customBonusCharacterIds.value();
        inCharacterList = std::find(ids.begin(), ids.end(), card.characterId) != ids.end();
    }

    bool supportUnitMatched = true;
    if (inCharacterList && card.characterId >= 21 && customBonusSupportUnits.has_value()) {
        const auto& supportUnits = customBonusSupportUnits.value();
        auto it = supportUnits.find(card.characterId);
        if (it != supportUnits.end()) {
            int expectedSupportUnit = it->second;
            supportUnitMatched = card.supportUnit == expectedSupportUnit || card.supportUnit == Enums::Unit::none;
        }
    }

    const bool characterMatched = inCharacterList && supportUnitMatched;
    const bool attrMatched = customBonusAttr.has_value() && card.attr == customBonusAttr.value();

    if (characterMatched && attrMatched) {
        return 50.0;
    }
    if (characterMatched || attrMatched) {
        return 25.0;
    }
    return 0.0;
}

CardEventBonusInfo CardEventCalculator::getCardEventBonus(
    const UserCard& userCard,
    int eventId,
    const std::optional<std::vector<int>>& customBonusCharacterIds,
    const std::optional<int>& customBonusAttr,
    const std::optional<std::unordered_map<int, int>>& customBonusSupportUnits
)
{
    const Card* cardPtr = this->dataProvider.masterData->findCardById(userCard.cardId);
    if (cardPtr == nullptr) {
        throw ElementNoFoundError("Card not found for cardId=" + std::to_string(userCard.cardId));
    }
    const Card& card = *cardPtr;
    auto& eventRarityBonusRates = this->dataProvider.masterData->eventRarityBonusRates;

    if (eventId == this->dataProvider.masterData->getNoEventFakeEventId(Enums::EventType::marathon)
     || eventId == this->dataProvider.masterData->getNoEventFakeEventId(Enums::EventType::cheerful)) {
        if (!customBonusCharacterIds.has_value() && !customBonusAttr.has_value()) {
            return {};
        }
    }

    double basicBonus = this->getEventDeckBonus(eventId, card);
    basicBonus += getCustomEventDeckBonus(card, customBonusCharacterIds, customBonusAttr, customBonusSupportUnits);

    const auto& masterRankBonus = findOrThrow(
        eventRarityBonusRates,
        [&](const EventRarityBonusRate& it) {
            return it.cardRarityType == card.cardRarityType && it.masterRank == userCard.masterRank;
        },
        [&]() {
            return "Event Rarity Bonus Rate not found for cardRarityType="
                + std::to_string(card.cardRarityType)
                + " masterRank="
                + std::to_string(userCard.masterRank);
        }
    );
    basicBonus += masterRankBonus.bonusRate;

    double limitedBonus = 0.0;
    double leaderLimitBonus = 0.0;
    const EventCard* eventCard = this->dataProvider.masterData->findEventCard(eventId, card.id);
    if (eventCard != nullptr) {
        limitedBonus = eventCard->bonusRate;
        leaderLimitBonus = eventCard->leaderBonusRate;
    }

    if (this->dataProvider.masterData->isWorldBloomFinale(eventId)) {
        double leaderHonorBonus = 0.0;
        bool hasEventHonorBonusMaster = false;
        // 逐卡只查本角色的少数几条称号加成；用户称号ID在DataProvider::init中预先排序，
        // 未初始化（数量对不上）时退回线性查找
        const auto& userData = *this->dataProvider.userData;
        const auto& sortedHonorIds = userData.sortedUserHonorIds;
        bool useSorted = sortedHonorIds.size() == userData.userHonors.size();
        auto userHasHonor = [&](int honorId) {
            if (useSorted) {
                return std::binary_search(sortedHonorIds.begin(), sortedHonorIds.end(), honorId);
            }
            return std::any_of(userData.userHonors.begin(), userData.userHonors.end(),
                [&](const UserHonor& userHonor) { return userHonor.honorId == honorId; });
        };
        for (const auto& it : this->dataProvider.masterData->eventHonorBonuses) {
            if (it.eventId != eventId || it.leaderGameCharacterId != card.characterId) {
                continue;
            }
            hasEventHonorBonusMaster = true;
            if (userHasHonor(it.honorId)) {
                leaderHonorBonus += it.bonusRate;
            }
        }
        if (!hasEventHonorBonusMaster && eventId == legacyWorldBloom2FinaleEventId) {
            const auto& honorBonuses =
                this->dataProvider.userData->userCharacterFinalChapterHonorEventBonusMap;
            auto honorBonus = honorBonuses.find(card.characterId);
            if (honorBonus != honorBonuses.end()) {
                leaderHonorBonus = honorBonus->second;
            }
        }
        if (leaderLimitBonus == 0.0
         && eventCard != nullptr
         && (eventId == legacyWorldBloom2FinaleEventId
          || this->dataProvider.masterData->isWorldBloomFakeFinale(eventId))) {
            leaderLimitBonus = 20.0;
        }
        return CardEventBonusInfo{
            .maxBonus = basicBonus + limitedBonus + leaderHonorBonus + leaderLimitBonus,
            .minBonus = basicBonus,
            .limitedBonus = limitedBonus,
            .leaderHonorBonus = leaderHonorBonus,
            .leaderLimitBonus = leaderLimitBonus,
        };
    }

    return CardEventBonusInfo{
        .maxBonus = basicBonus + limitedBonus,
        .minBonus = basicBonus + limitedBonus,
        .limitedBonus = limitedBonus,
        .leaderHonorBonus = 0.0,
        .leaderLimitBonus = 0.0,
    };
}
