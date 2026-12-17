#include "deck-information/deck-calculator.h"
#include "common/timer.h"
#include "deck-calculator.h"

#include <algorithm>
#include <bit>
#include <array>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string>

DeckBonusInfo DeckCalculator::getDeckBonus(
    const std::vector<const CardDetail *> &deckCards,
    std::optional<int> eventType,
    std::optional<int> eventId
)
{
    DeckBonusInfo ret{};

    // 如果没有预处理好活动加成，则返回空（cardBonus已零初始化）
    for (const auto &card : deckCards)
        if (!card->maxEventBonus.has_value()) {
            return ret;
        }

    // 正常加成
    for (int i = 0; i < (int)deckCards.size(); i++) {
        ret.cardBonus[i] = deckCards[i]->maxEventBonus.value();
    }

    if (eventId.has_value() && this->dataProvider.masterData->isWorldBloomFinale(eventId.value())) {
        // Leader-only finale bonuses only apply to the first card.
        for (int i = 1; i < (int)deckCards.size(); i++) {
            ret.cardBonus[i] -= deckCards[i]->leaderHonorEventBonus.value_or(0.0);
            ret.cardBonus[i] -= deckCards[i]->leaderLimitEventBonus.value_or(0.0);
        }
    }

    if (eventId.has_value()) {
        int limitedBonusCountLimit = this->dataProvider.masterData->getEventCardBonusCountLimit(eventId.value());
        int limitedEventBonusNum = 0;
        for (int i = 0; i < (int)deckCards.size(); i++) {
            if (deckCards[i]->limitedEventBonus.value_or(0.) <= 0) {
                continue;
            }
            limitedEventBonusNum++;
            if (limitedEventBonusNum > limitedBonusCountLimit) {
                ret.cardBonus[i] -= deckCards[i]->limitedEventBonus.value();
            }
        }
    }

    // WL异色加成
    if (eventType == Enums::EventType::world_bloom) 
    {
        auto& worldBloomDifferentAttributeBonuses = this->dataProvider.masterData->worldBloomDifferentAttributeBonuses;
        bool attr_vis[10] = {};
        for (const auto &card : deckCards) 
            attr_vis[card->attr] = true;
        int attr_count = 0;
        for (int i = 0; i < 10; ++i) 
            attr_count += attr_vis[i];
        auto it = findOrThrow(worldBloomDifferentAttributeBonuses, [&](const auto &it) { 
            return it.attributeCount == attr_count; 
        }, [&]() { return "World bloom different attribute bonus not found for attributeCount=" + std::to_string(attr_count); });
        ret.diffAttrBonus = it.bonusRate;
    }

    if (eventId.has_value()
     && this->dataProvider.masterData->isWorldBloomFinale(eventId.value())
     && this->dataProvider.masterData->getWorldBloomEventTurn(eventId.value()) == 3) {
        std::array<int, 5> shuffleUnits{};
        int shuffleUnitCount = 0;
        for (const auto* card : deckCards) {
            // CardService stores a virtual singer's support unit first and its
            // original unit last. Shuffle rules count every virtual singer as
            // Virtual Singer, never as that support unit.
            if (card->units.empty()) {
                continue;
            }
            int unit = card->units.back();
            if (std::find(
                shuffleUnits.begin(),
                shuffleUnits.begin() + shuffleUnitCount,
                unit
            ) == shuffleUnits.begin() + shuffleUnitCount) {
                shuffleUnits[shuffleUnitCount++] = unit;
            }
        }
        ret.shuffleUnitBonus = this->dataProvider.masterData->getWorldBloomShuffleUnitBonus(
            eventId.value(),
            shuffleUnitCount
        );
    }

    ret.totalBonus = ret.diffAttrBonus + ret.shuffleUnitBonus;
    for (int i = 0; i < (int)deckCards.size(); i++) {
        ret.totalBonus += ret.cardBonus[i];
    }
    return ret;
}

SupportDeckBonus DeckCalculator::getSupportDeckBonus(
    const std::vector<const CardDetail*> &deckCards, 
    const std::vector<SupportDeckCard>& supportCards, 
    int supportDeckCount,
    bool includeCards
)
{
    SupportDeckBonus ret{};
    if (includeCards) {
        ret.cards.reserve(supportDeckCount);
    }
    int count = 0;

    for (const auto &card : supportCards) {
        // 支援卡组的卡不能和主队伍重复，需要排除掉
        if (std::find_if(deckCards.begin(), deckCards.end(), [&](const auto &it) { 
            return it->cardId == card.cardId;
        }) != deckCards.end()) 
            continue;
        if (includeCards) {
            CardDetail supportCard{};
            supportCard.cardId = card.cardId;
            supportCard.supportDeckBonus = card.bonus;
            supportCard.skillLevel = card.skillLevel;
            supportCard.masterRank = card.masterRank;
            supportCard.level = card.level;
            supportCard.afterTraining = card.afterTraining;
            supportCard.defaultImage = card.defaultImage;
            ret.cards.push_back(supportCard);
        }
        ret.bonus += card.bonus;
        count++;
        if (count >= supportDeckCount) return ret;
    }
    // 就算组不出完整的支援卡组也得返回
    return ret;
}

bool DeckCalculator::isMultiUnitDeck(const std::vector<const CardDetail*>& deckCards)
{
    // 组合ID都是较小的enum值，用位集合代替set（卡组评估热路径）
    auto bit = [](int unit) -> uint64_t { return unit >= 0 && unit < 64 ? (uint64_t(1) << unit) : 0; };
    uint64_t units = 0;
    for (const auto* card : deckCards) {
        if (getCardCharacterUnit(*card) != Enums::Unit::piapro)
            units |= bit(getCardCharacterUnit(*card));
    }
    bool needVirtualSinger = false;
    for (const auto* card : deckCards) {
        if (getCardCharacterUnit(*card) != Enums::Unit::piapro)
            continue;
        int supportUnit = getCardSupportUnit(*card);
        if (supportUnit == Enums::Unit::none || (units & bit(supportUnit)))
            needVirtualSinger = true;
        else
            units |= bit(supportUnit);
    }
    if (needVirtualSinger)
        units |= bit(Enums::Unit::piapro);
    return std::popcount(units) > 1;
}

int DeckCalculator::getHonorBonusPower()
{
    auto& userHonors = this->dataProvider.userData->userHonors;
    int bonus = 0;
    for (const auto &userHonor : userHonors) {
        auto& honor = this->dataProvider.masterData->getHonorById(userHonor.honorId);
        auto levelIt = std::find_if(honor.levels.begin(), honor.levels.end(), [&](const auto &it) {
            return it.level == userHonor.level;
        });
        if (levelIt == honor.levels.end()) {
            throw ElementNoFoundError("Honor level not found for honorId=" + std::to_string(userHonor.honorId) + " level=" + std::to_string(userHonor.level));
        }
        bonus += levelIt->bonus;
    }
    return bonus;
}


std::vector<DeckDetail> DeckCalculator::getDeckDetailByCards(
    const std::vector<const CardDetail*> &cardDetails,
    std::map<int, std::vector<SupportDeckCard>>& supportCards,
    int honorBonus,
    std::optional<int> eventType,
    std::optional<int> eventId,
    SkillReferenceChooseStrategy skillReferenceChooseStrategy,
    bool keepAfterTrainingState,
    bool bestSkillAsLeader,
    MultiUnitBonusEvaluation multiUnitEval
)
{
    std::vector<DeckDetail> ret{};
    forEachDeckDetail(
        cardDetails, supportCards, honorBonus, eventType, eventId,
        skillReferenceChooseStrategy, keepAfterTrainingState, bestSkillAsLeader,
        [&](const DeckDetail& deckDetail) { ret.push_back(deckDetail); },
        multiUnitEval
    );
    return ret;
}

void DeckCalculator::forEachDeckDetail(
    const std::vector<const CardDetail*> &cardDetails,
    std::map<int, std::vector<SupportDeckCard>>& supportCards,
    int honorBonus,
    std::optional<int> eventType,
    std::optional<int> eventId,
    SkillReferenceChooseStrategy skillReferenceChooseStrategy,
    bool keepAfterTrainingState,
    bool bestSkillAsLeader,
    const std::function<void(const DeckDetail&)>& visitor,
    MultiUnitBonusEvaluation multiUnitEval
)
{
    // 下面按卡位使用定长5的数组；组合/属性/角色的取值范围已在CardCalculator::getCardDetail校验
    if (cardDetails.empty() || cardDetails.size() > 5) [[unlikely]]
        throw std::invalid_argument("Deck must have 1-5 cards, got " + std::to_string(cardDetails.size()));

    // 活动加成
    auto eventBonusInfo = getDeckBonus(cardDetails, eventType, eventId);
    
    // 支援加成
    SupportDeckBonus supportDeckBonus{};
    if (supportCards.size()) {
        std::vector<SupportDeckCard>* pSupportCards = nullptr;
        if (eventId.has_value() && this->dataProvider.masterData->isWorldBloomFinale(eventId.value()))
            pSupportCards = &supportCards[cardDetails[0]->characterId]; // 终章支援角色为队长角色
        else
            pSupportCards = &(supportCards.begin()->second);    // 普通wl只会处理出一组支援卡牌列表
        supportDeckBonus = this->getSupportDeckBonus(
            cardDetails, *pSupportCards, 
            this->getWorldBloomSupportDeckCount(eventId.value_or(0))
        );
    }

    // 预处理队伍和属性，存储每个队伍或属性出现的次数
    int card_num = int(cardDetails.size());
    int attr_map[16] = {};
    int unit_map[16] = {};
    for (auto p : cardDetails) {
        auto& cardDetail = *p;
        attr_map[cardDetail.attr]++;
        for (const auto &key : cardDetail.units) {
            unit_map[key]++;
        }
    }
    int unit_num = 0;
    for (int i = 0; i < 16; ++i) 
        unit_num += bool(unit_map[i]);

    // 多组合加成：只有卡牌带有多组合综合力表（用户区域道具有multi_unit效果且未force_off）时才需要判定
    bool useMultiUnitPower = false;
    if (multiUnitEval != MultiUnitBonusEvaluation::ForceOff) {
        bool hasMultiUnitPower = std::any_of(cardDetails.begin(), cardDetails.end(), [](const CardDetail* card) {
            return !card->multiUnitPower.empty();
        });
        useMultiUnitPower = hasMultiUnitPower
            && (multiUnitEval == MultiUnitBonusEvaluation::ForceOn || isMultiUnitDeck(cardDetails));
    }

    // 计算当前卡组的综合力，要加上称号的固定加成
    std::array<DeckCardPowerDetail, 5> cardPower{};
    for (int i = 0; i < card_num; ++i) {
        auto& cardDetail = *cardDetails[i];
        if (useMultiUnitPower && !cardDetail.multiUnitPower.empty()) {
            // 全员匹配与客户端CheckAllMember*Match一致：5人且每人的角色组合或支援组合为该组合
            int supportUnit = getCardSupportUnit(cardDetail);
            cardPower[i] = cardDetail.multiUnitPower[multiUnitPowerIndex(
                unit_map[getCardCharacterUnit(cardDetail)] == 5,
                supportUnit != Enums::Unit::none && unit_map[supportUnit] == 5,
                attr_map[cardDetail.attr] == 5
            )];
            continue;
        }
        DeckCardPowerDetail powerDetail = {};
        for (const auto &unit : cardDetail.units) {
            auto current = cardDetail.power.get(unit, unit_map[unit], attr_map[cardDetail.attr]);
            // 有多个组合时，取最高加成组合
            powerDetail = current.total > powerDetail.total ? current : powerDetail;
        }
        cardPower[i] = powerDetail;
    }
    DeckPowerDetail power{};
    for (int i = 0; i < card_num; ++i) {
        auto& p = cardPower[i];
        power.base += p.base;
        power.areaItemBonus += p.areaItemBonus;
        power.characterBonus += p.characterBonus;
        power.fixtureBonus += p.fixtureBonus;
        power.gateBonus += p.gateBonus;
        power.total += p.total;
    }
    power.honorBonus = honorBonus;
    power.total += honorBonus;
    if (eventType == Enums::EventType::world_bloom
     && eventId.has_value()
     && this->dataProvider.masterData->getWorldBloomEventTurn(eventId.value()) == 3) {
        power.total = std::min(power.total, worldBloom3TotalPowerLimit);
    }

    // 计算当前卡组每个卡牌的花前/花后固定技能效果（进Live之前）
    std::array<std::array<DeckCardSkillDetail, 2>, 5> prepareSkills{};
    int doubleSkillMask = 0;
    int needEnumerateStatusMask = 0;  
    int needEnumerateCount = 0;

    for (int i = 0; i < card_num; ++i) {
        auto& cardDetail = *cardDetails[i];
        // 获取普通技能效果（所有普通技能&bf花后）
        DeckCardSkillDetail s2 = {};
        // 组分技能效果（对vs有多个组合取最大）或 固定技能效果
        for (const auto &unit : cardDetail.units) {
            auto current = cardDetail.skill.get(unit, unit_map[unit], 1);
            if (current.scoreUp > s2.scoreUp) s2 = current;
        }

        // 获取双技能的花前技能效果，以及判断是否需要枚举技能状态
        DeckCardSkillDetail s1 = {};
        bool needEnumerate = false;

        // 吸分技能效果(max)
        auto current = cardDetail.skill.get(Enums::Unit::ref, 1, 1);
        current.scoreUp += current.scoreUpReferenceMax;   
        if (current.skillId != s2.skillId) {
            if (current.scoreUp > s1.scoreUp) {
                s1 = current;
                needEnumerate = true;   // 吸分技能需要枚举
            }
        } else if (current.hasScoreUpReference && current.scoreUp > s2.scoreUp) {
            // 未特训的BFes卡只有花前技能，s2取到的是同一技能的保底值；吸分是它唯一的状态，不用枚举
            s2 = current;
        }
        // 异组技能效果
        current = cardDetail.skill.get(Enums::Unit::diff, unit_num - 1, 1);
        if (current.skillId != s2.skillId) {
            if (current.scoreUp > s1.scoreUp) {
                s1 = current;
                needEnumerate = false;  // 异组技能不需要枚举
            }
        } else if (current.scoreUp > s2.scoreUp) {
            // 同上：未特训的VS BFes卡的异组加成
            s2 = current;
        }

        // 记录有双技能的位置
        if(s1.skillId) doubleSkillMask |= (1 << i); 

        if (keepAfterTrainingState) {
            // 如果指定不改变状态，则无论如何都不枚举，并且根据用户选择的状态设置
            if(cardDetail.defaultImage != Enums::DefaultImage::special_training && s2.isAfterTraining)
                s2 = s1; // 用户设置花前技能
        } else {
            if (needEnumerate) {
                // 需要枚举则记录需要枚举的位置
                needEnumerateStatusMask |= (1 << i);   
                needEnumerateCount++;
            } else {
                // 不需要枚举则固定为两个技能的最大值；平分时保留花前技能，
                // 否则 BFes/双技能卡会显示花前技能数值但回到花后缩略图。
                s2 = (s2.scoreUp > s1.scoreUp ? s2 : s1); 
            }
        }

        prepareSkills[i] = { s1, s2 };
    }

    // 枚举技能状态，计算当前卡组的实际技能效果（包括选择花前/花后技能），并归纳卡牌在队伍中的详情信息
    // 每个候选卡组都会走到这里，缓冲区用thread_local复用，避免逐候选堆分配
    std::array<DeckCardSkillDetail, 5> skills{};
    std::array<int, 5> order{};
    static thread_local std::vector<double> memberSkillMaxs{};
    static thread_local std::vector<std::pair<double, double>> scoreUps{};
    scoreUps.clear();
    scoreUps.reserve(1 << needEnumerateCount);
    static thread_local DeckDetail deckDetailScratch{};
    for (int mask = needEnumerateStatusMask; mask >= 0; mask = mask ? (mask - 1) & needEnumerateStatusMask : -1) {
        // 根据mask枚举花前/花后技能状态，计算实际技能
        for (int i = 0; i < card_num; ++i) {
            auto& s1 = prepareSkills[i][0]; // 花前技能
            auto& s2 = prepareSkills[i][1]; // 花后技能（或者已经被花前技能替换的技能）
            auto& s = (mask & (1 << i)) ? s1 : s2; // 实际技能，0为花后技能，1为花前技能
            s.scoreUpToReference = s.scoreUp; // 此时的值为吸分技能能吸取的值
            skills[i] = s;
        } 

        // 计算枚举状态的技能的实际值
        for (int i = 0; i < card_num; ++i) {
            auto& s = skills[i];

            // 吸分
            if (s.hasScoreUpReference) {
                s.scoreUp -= s.scoreUpReferenceMax; // 从max回到还没吸的基础值
                memberSkillMaxs.clear();
                // 收集其他成员的技能最大值
                for (int j = 0; j < card_num; ++j) if (i != j) {
                    double m = skills[j].scoreUpToReference;
                    m = std::min(std::floor(m * s.scoreUpReferenceRate / 100.), s.scoreUpReferenceMax);
                    memberSkillMaxs.push_back(m);
                }
                // 不同选择策略；单卡卡组（挑战live卡不足时）没有可吸取的成员，吸取值保持0
                double chosenSkillMax = 0;
                if (memberSkillMaxs.empty()) {
                    // 空集合不能取max/min，也不能除以0
                }
                else if (skillReferenceChooseStrategy == SkillReferenceChooseStrategy::Max) 
                    chosenSkillMax = *std::max_element(memberSkillMaxs.begin(), memberSkillMaxs.end());
                else if (skillReferenceChooseStrategy == SkillReferenceChooseStrategy::Min)
                    chosenSkillMax = *std::min_element(memberSkillMaxs.begin(), memberSkillMaxs.end());
                else if (skillReferenceChooseStrategy == SkillReferenceChooseStrategy::Average)
                    chosenSkillMax = std::accumulate(memberSkillMaxs.begin(), memberSkillMaxs.end(), 0.0) / memberSkillMaxs.size();
                s.scoreUp += chosenSkillMax; 
            } 
        }

        std::iota(order.begin(), order.begin() + card_num, 0);
        if (bestSkillAsLeader) {
            // 如果需要，调整最大技能的卡为队长
            int bestIndex = std::max_element(order.begin(), order.begin() + card_num, [&skills, &cardDetails](int x, int y) {
                return std::tuple(skills[x].scoreUp, -cardDetails[x]->cardId) < std::tuple(skills[y].scoreUp, -cardDetails[y]->cardId);
            }) - order.begin();
            if (bestIndex != 0) std::swap(order[0], order[bestIndex]);
        } else {
            // 否则只需要队长之后的按卡牌ID排序
            std::sort(order.begin() + 1, order.begin() + card_num, [&cardDetails](int x, int y) {
                return cardDetails[x]->cardId < cardDetails[y]->cardId;
            });
        }

        // 检查当前队长技能/其他成员技能的总和，如果都劣于或等于之前某组，则不用考虑该组
        // 分开考虑队长和其他成员，是考虑到协力和单人live技能机制不同
        double leaderScoreUp = 0, otherScoreUpSum = 0;
        for (int pos = 0; pos < card_num; ++pos) {
            int i = order[pos];
            if (pos == 0) leaderScoreUp = skills[i].scoreUp;
            else otherScoreUpSum += skills[i].scoreUp;
        }
        bool skip = false;
        for (const auto& scoreUp : scoreUps) {
            if (scoreUp.first >= leaderScoreUp && scoreUp.second >= otherScoreUpSum) {
                skip = true;
                break;
            }
        }
        if (skip) continue;
        scoreUps.push_back({ leaderScoreUp, otherScoreUpSum });

        // 归纳卡牌在队伍中的详情信息（复用scratch中的cards缓冲区）
        // 注意：与既有行为保持一致，这里遍历完整的order数组（card_num<5时会重复填充队长位卡牌）
        auto& cards = deckDetailScratch.cards;
        cards.clear();
        cards.reserve(order.size());
        for (auto i : order) {
            auto& cardDetail = *cardDetails[i];

            // 如果确实是双技能，根据技能调整卡面状态
            int defaultImage = cardDetail.defaultImage;
            if (doubleSkillMask & (1 << i)) {
                defaultImage = skills[i].isAfterTraining ? Enums::DefaultImage::special_training : Enums::DefaultImage::original;
            }

            cards.push_back(DeckCardDetail{
                cardDetail.cardId,
                cardDetail.level,
                cardDetail.skillLevel,
                cardDetail.masterRank,
                cardPower[i],
                eventBonusInfo.cardBonus[i],
                skills[i],
                cardDetail.episode1Read,
                cardDetail.episode2Read,
                cardDetail.afterTraining,
                defaultImage,
                cardDetail.hasCanvasBonus,
            });
        }

        // 计算多人live的技能实效
        double multiLiveScoreUp = 0;
        multiLiveScoreUp += skills[order[0]].scoreUp;
        for (int i = 1; i < card_num; ++i)
            multiLiveScoreUp += skills[order[i]].scoreUp * 0.2;

        deckDetailScratch.power = power;
        deckDetailScratch.eventBonus = eventBonusInfo.totalBonus;
        deckDetailScratch.supportDeckBonus = supportDeckBonus.bonus;
        deckDetailScratch.supportDeckCards = std::nullopt;
        deckDetailScratch.multiLiveScoreUp = multiLiveScoreUp;
        visitor(deckDetailScratch);
    }
}


int DeckCalculator::getWorldBloomSupportDeckCount(int eventId) const
{
    int turn = this->dataProvider.masterData->getWorldBloomEventTurn(eventId);
    // wl1 12, wl2 20, wl3 25
    return turn == 1 ? 12 : (turn == 2 ? 20 : 25);
}
