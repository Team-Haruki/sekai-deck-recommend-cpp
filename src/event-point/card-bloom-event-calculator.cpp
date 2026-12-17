#include "event-point/card-bloom-event-calculator.h"

std::optional<double> CardBloomEventCalculator::getCardSupportDeckBonus(
    const UserCard &userCard,
    int eventId,
    int specialCharacterId,
    bool requireSpecialUnitMatch
)
{
    if (specialCharacterId <= 0) return std::nullopt;
    const Card* cardPtr = dataProvider.masterData->findCardById(userCard.cardId);
    if (cardPtr == nullptr) {
        throw ElementNoFoundError("Support Deck Card not found for cardId=" + std::to_string(userCard.cardId));
    }
    const Card& card = *cardPtr;

    if (requireSpecialUnitMatch) {
        // 需要先判断一张卡牌是否是指定组合，如果不是的话不使用支援加成
        auto& gameCharacterUnits = dataProvider.masterData->gameCharacterUnits;
        auto specialUnit = findOrThrow(gameCharacterUnits, [&](const GameCharacterUnit& it) {
                return it.gameCharacterId == specialCharacterId;
            }, [&]() { return "Game character unit not found for gameCharacterId=" + std::to_string(specialCharacterId); }
        ).unit;
        auto cardUnits = this->cardService.getCardUnits(card);
        if (std::find(cardUnits.begin(), cardUnits.end(), specialUnit) == cardUnits.end())
            return std::nullopt;
    }
    
    auto turn = dataProvider.masterData->getWorldBloomEventTurn(eventId);
    auto& worldBloomSupportDeckBonuses = (
        turn == 1 ? dataProvider.masterData->worldBloomSupportDeckBonusesWL1 :
        turn == 2 ? dataProvider.masterData->worldBloomSupportDeckBonusesWL2 :
                    dataProvider.masterData->worldBloomSupportDeckBonusesWL3
    );
    auto& bonus = findOrThrow(worldBloomSupportDeckBonuses, [&](const WorldBloomSupportDeckBonus& it) {
            return it.cardRarityType == card.cardRarityType; 
        }, [&]() { return "World Bloom Support Deck Bonus not found for cardRarityType=" + std::to_string(card.cardRarityType); }
    );
    double total = 0;

    // 角色加成
    int type = (card.characterId == specialCharacterId) ? Enums::WorldBloomSupportDeckCharacterType::specific : Enums::WorldBloomSupportDeckCharacterType::others;
    total += findOrThrow(bonus.worldBloomSupportDeckCharacterBonuses, [&](const WorldBloomSupportDeckCharacterBonus& it) { 
            return it.worldBloomSupportDeckCharacterType == type; 
        }, [&]() { return "World Bloom Support Deck Character Bonus not found for type=" + std::to_string(type); }
    ).bonusRate;
    // 专精等级加成
    total += findOrThrow(bonus.worldBloomSupportDeckMasterRankBonuses, [&](const WorldBloomSupportDeckMasterRankBonus& it) { 
            return it.masterRank == userCard.masterRank; 
        }, [&]() { return "World Bloom Support Deck Master Rank Bonus not found for masterRank=" + std::to_string(userCard.masterRank); }
    ).bonusRate;
    // 技能等级加成
    total += findOrThrow(bonus.worldBloomSupportDeckSkillLevelBonuses, [&](const WorldBloomSupportDeckSkillLevelBonus& it) { 
            return it.skillLevel == userCard.skillLevel; 
        }, [&]() { return "World Bloom Support Deck Skill Level Bonus not found for skillLevel=" + std::to_string(userCard.skillLevel); }
    ).bonusRate;

    // 4.5周年，新增了上一期WL卡牌额外加成
    auto& worldBloomSupportDeckUnitEventLimitedBonuses = dataProvider.masterData->worldBloomSupportDeckUnitEventLimitedBonuses;
    for (const auto& bonus : worldBloomSupportDeckUnitEventLimitedBonuses) {
        // 找到合适的卡牌加成
        if (bonus.eventId == eventId && bonus.gameCharacterId == specialCharacterId && bonus.cardId == card.id) {
            total += bonus.bonusRate;
        }
    }
    return total;
}

std::array<std::optional<double>, 27> CardBloomEventCalculator::getCardSupportDeckBonusForAllCharacters(
    const UserCard &userCard,
    int eventId,
    bool requireSpecialUnitMatch
)
{
    std::array<std::optional<double>, 27> result{};
    const Card* cardPtr = dataProvider.masterData->findCardById(userCard.cardId);
    if (cardPtr == nullptr) {
        throw ElementNoFoundError("Support Deck Card not found for cardId=" + std::to_string(userCard.cardId));
    }
    const Card& card = *cardPtr;

    // 哪些角色的团队包含这张卡
    std::array<bool, 27> matched{};
    matched.fill(true);
    if (requireSpecialUnitMatch) {
        auto& gameCharacterUnits = dataProvider.masterData->gameCharacterUnits;
        auto cardUnits = this->cardService.getCardUnits(card);
        for (int characterId = 1; characterId <= 26; ++characterId) {
            auto specialUnit = findOrThrow(gameCharacterUnits, [&](const GameCharacterUnit& it) {
                    return it.gameCharacterId == characterId;
                }, [&]() { return "Game character unit not found for gameCharacterId=" + std::to_string(characterId); }
            ).unit;
            matched[characterId] = std::find(cardUnits.begin(), cardUnits.end(), specialUnit) != cardUnits.end();
        }
    }
    bool anyMatched = false;
    for (int characterId = 1; characterId <= 26; ++characterId) anyMatched |= matched[characterId];
    if (!anyMatched) return result;

    auto turn = dataProvider.masterData->getWorldBloomEventTurn(eventId);
    auto& worldBloomSupportDeckBonuses = (
        turn == 1 ? dataProvider.masterData->worldBloomSupportDeckBonusesWL1 :
        turn == 2 ? dataProvider.masterData->worldBloomSupportDeckBonusesWL2 :
                    dataProvider.masterData->worldBloomSupportDeckBonusesWL3
    );
    auto& bonus = findOrThrow(worldBloomSupportDeckBonuses, [&](const WorldBloomSupportDeckBonus& it) {
            return it.cardRarityType == card.cardRarityType; 
        }, [&]() { return "World Bloom Support Deck Bonus not found for cardRarityType=" + std::to_string(card.cardRarityType); }
    );
    auto characterBonus = [&](int type) {
        return findOrThrow(bonus.worldBloomSupportDeckCharacterBonuses, [&](const WorldBloomSupportDeckCharacterBonus& it) { 
                return it.worldBloomSupportDeckCharacterType == type; 
            }, [&]() { return "World Bloom Support Deck Character Bonus not found for type=" + std::to_string(type); }
        ).bonusRate;
    };
    std::optional<double> specificBonus, othersBonus;
    double masterRankBonus = findOrThrow(bonus.worldBloomSupportDeckMasterRankBonuses, [&](const WorldBloomSupportDeckMasterRankBonus& it) { 
            return it.masterRank == userCard.masterRank; 
        }, [&]() { return "World Bloom Support Deck Master Rank Bonus not found for masterRank=" + std::to_string(userCard.masterRank); }
    ).bonusRate;
    double skillLevelBonus = findOrThrow(bonus.worldBloomSupportDeckSkillLevelBonuses, [&](const WorldBloomSupportDeckSkillLevelBonus& it) { 
            return it.skillLevel == userCard.skillLevel; 
        }, [&]() { return "World Bloom Support Deck Skill Level Bonus not found for skillLevel=" + std::to_string(userCard.skillLevel); }
    ).bonusRate;

    for (int characterId = 1; characterId <= 26; ++characterId) {
        if (!matched[characterId]) continue;
        // 与getCardSupportDeckBonus相同的求和顺序
        double total = 0;
        if (card.characterId == characterId) {
            if (!specificBonus) specificBonus = characterBonus(Enums::WorldBloomSupportDeckCharacterType::specific);
            total += *specificBonus;
        } else {
            if (!othersBonus) othersBonus = characterBonus(Enums::WorldBloomSupportDeckCharacterType::others);
            total += *othersBonus;
        }
        total += masterRankBonus;
        total += skillLevelBonus;
        result[characterId] = total;
    }
    // 上一期WL卡牌额外加成
    for (const auto& limitedBonus : dataProvider.masterData->worldBloomSupportDeckUnitEventLimitedBonuses) {
        if (limitedBonus.eventId == eventId && limitedBonus.cardId == card.id
            && limitedBonus.gameCharacterId >= 1 && limitedBonus.gameCharacterId <= 26
            && result[limitedBonus.gameCharacterId].has_value()) {
            *result[limitedBonus.gameCharacterId] += limitedBonus.bonusRate;
        }
    }
    return result;
}
