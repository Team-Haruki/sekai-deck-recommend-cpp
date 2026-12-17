#ifndef CARD_BLOOM_EVENT_CALCULATOR_H
#define CARD_BLOOM_EVENT_CALCULATOR_H

#include "data-provider/data-provider.h"
#include "card-information/card-service.h"
#include <array>
#include <optional>


class CardBloomEventCalculator {

    DataProvider dataProvider;
    CardService cardService;

public:

    CardBloomEventCalculator(const DataProvider& dataProvider) : 
        dataProvider(dataProvider),
        cardService(dataProvider) {}

    /**
     * 获取单张卡牌的支援加成
     * 默认要求支援卡牌属于对应团队；仅团主卡筛选时可关闭该限制，避免支援池被主卡筛选间接打空
     * 未指定支援角色时返回值为nullopt
     * @param userCard 用户卡牌
     * @param eventId 活动ID
     * @param specialCharacterId 指定的加成角色
     * @param requireSpecialUnitMatch 是否要求支援卡牌属于指定角色对应团队
     */
    std::optional<double> getCardSupportDeckBonus(
        const UserCard& userCard,
        int eventId,
        int specialCharacterId,
        bool requireSpecialUnitMatch = true
    );

    /**
     * 一次算出单张卡牌对每个角色（下标1-26）的支援加成，下标0不使用
     * 与逐个角色调用getCardSupportDeckBonus的结果完全一致（含求和顺序），
     * 但卡牌、稀有度、专精和技能等级只查一次，供终章为所有队长角色构建支援列表
     */
    std::array<std::optional<double>, 27> getCardSupportDeckBonusForAllCharacters(
        const UserCard& userCard,
        int eventId,
        bool requireSpecialUnitMatch = true
    );

};

#endif // CARD_BLOOM_EVENT_CALCULATOR_H
