#include "deck-recommend/base-deck-recommend.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <unordered_map>


void BaseDeckRecommend::findBestCardsSA(
    int liveType,
    const DeckRecommendConfig& cfg,
    Rng& rng,
    const std::vector<CardDetail> &cardDetails,     // 所有参与组队的卡牌
    std::map<int, std::vector<SupportDeckCard>>& supportCards,        // 全部卡牌（用于计算支援卡组加成）
    const std::function<Score(const DeckDetail &)> &scoreFunc,    
    RecommendCalcInfo& saInfo,
    int limit, 
    bool isChallengeLive, 
    int member, 
    int honorBonus, 
    std::optional<int> eventType, 
    std::optional<int> eventId,
    const std::vector<CardDetail>& fixedCards
)
{
    if (isChallengeLive) {
        member = std::min(member, int(cardDetails.size()));
    }

    member -= int(fixedCards.size());
    bool isWorldBloomFinale = eventId.has_value() && this->dataProvider.masterData->isWorldBloomFinale(eventId.value());
    auto remainingFixedCharacters = resolveRemainingFixedCharacters(
        cfg,
        fixedCards,
        isWorldBloomFinale
    );
    std::set<int> remainingFixedCharacterSet(
        remainingFixedCharacters.begin(),
        remainingFixedCharacters.end()
    );
    if (member < int(remainingFixedCharacters.size())) {
        return;
    }

    constexpr int MAX_CID = CHARACTER_ID_MAX + 1;
    // CardDetail结构体很大，这里只按指针归类，避免整块拷贝
    std::vector<const CardDetail*> charaCardDetails[MAX_CID] = {};
    for (const auto& card : cardDetails) {
        charaCardDetails[card.characterId].push_back(&card);
    }
    auto searchValue = [&](const CardDetail& card) {
        auto powerNorm = std::max(0.0, double(card.power.max) / POWER_MAX);
        auto skillNorm = std::max(0.0, double(card.skill.max) / SKILL_MAX);
        if (cfg.target == RecommendTarget::Skill) {
            return skillNorm;
        }
        if (cfg.target == RecommendTarget::Score || cfg.target == RecommendTarget::Bonus) {
            auto eventBonus = std::max(
                card.maxEventBonus.value_or(0.0),
                card.limitedEventBonus.value_or(0.0)
            );
            auto eventNorm = std::max(0.0, eventBonus / 70.0);
            auto supportNorm = std::max(0.0, card.supportDeckBonus.value_or(0.0) / 50.0);
            if (cfg.target == RecommendTarget::Bonus) {
                return 1.30 * eventNorm + 0.35 * supportNorm + 0.10 * powerNorm + 0.05 * skillNorm;
            }
            return 0.70 * powerNorm + 0.95 * skillNorm + 0.20 * eventNorm + 0.10 * supportNorm;
        }
        if (cfg.target == RecommendTarget::Mysekai) {
            auto eventBonus = std::max(
                card.maxEventBonus.value_or(0.0),
                card.limitedEventBonus.value_or(0.0)
            );
            auto eventNorm = std::max(0.0, eventBonus / 70.0);
            auto supportNorm = std::max(0.0, card.supportDeckBonus.value_or(0.0) / 50.0);
            return 0.90 * powerNorm + 1.35 * eventNorm + 0.25 * supportNorm;
        }
        return powerNorm;
    };
    auto strongerCard = [&](const CardDetail* a, const CardDetail* b) {
        auto av = searchValue(*a);
        auto bv = searchValue(*b);
        if (std::abs(av - bv) > 1e-12) {
            return av > bv;
        }
        if (a->power.max != b->power.max) {
            return a->power.max > b->power.max;
        }
        return a->cardId < b->cardId;
    };

    auto evaluateDeck = [&](const std::vector<const CardDetail*>& deck) {
        auto hash = calcDeckHash(deck);
        auto it = saInfo.deckTargetValueMap.find(hash);
        if (it != saInfo.deckTargetValueMap.end()) {
            return it->second;
        }

        auto ret = getBestPermutation(
            this->deckCalculator, deck, supportCards, scoreFunc,
            honorBonus, eventType, eventId, liveType, cfg
        );
        double targetValue = -1e18;
        if (ret.bestDeck.has_value()) {
            targetValue = ret.bestDeck.value().targetValue;
            saInfo.update(ret.bestDeck.value(), limit);
        } else {
            targetValue = -1e9 + ret.maxMultiLiveScoreUp;
        }
        saInfo.deckTargetValueMap[hash] = targetValue;
        return targetValue;
    };

    double temperature = cfg.saStartTemperature;
    auto start_time = std::chrono::high_resolution_clock::now();
    int iter_num = 0;
    int no_improve_iter_num = 0;
    double current_score = -1e18;
    double last_score = -1e18;
    std::set<int> deckCharacters{};
    std::set<int> deckCardIds{};

    std::vector<const CardDetail*> deck{};
    if (member > 0) {
        if (!isChallengeLive) {
            for (const auto& characterId : remainingFixedCharacters) {
                auto& cards = charaCardDetails[characterId];
                if (cards.empty()) {
                    return;
                }
                auto* max_card = *std::max_element(cards.begin(), cards.end(), [&](const CardDetail* a, const CardDetail* b) {
                    return strongerCard(b, a);
                });
                deck.push_back(max_card);
            }
            for (int i = 0; i < MAX_CID; ++i) {
                auto& cards = charaCardDetails[i];
                if (cards.empty()) {
                    continue;
                }
                if (std::find_if(fixedCards.begin(), fixedCards.end(), [&](const CardDetail& card) {
                        return card.characterId == i;
                    }) != fixedCards.end()) {
                    continue;
                }
                if (remainingFixedCharacterSet.count(i)) {
                    continue;
                }
                auto* max_card = *std::max_element(cards.begin(), cards.end(), [&](const CardDetail* a, const CardDetail* b) {
                    return strongerCard(b, a);
                });
                deck.push_back(max_card);
            }
        } else {
            for (const auto& card : cardDetails) {
                if (std::find_if(fixedCards.begin(), fixedCards.end(), [&](const CardDetail& fixedCard) {
                        return card.cardId == fixedCard.cardId;
                    }) != fixedCards.end()) {
                    continue;
                }
                deck.push_back(&card);
            }
        }

        if (!isChallengeLive && !remainingFixedCharacterSet.empty()) {
            std::vector<const CardDetail*> requiredDeck{};
            std::vector<const CardDetail*> flexibleDeck{};
            for (const auto* card : deck) {
                if (remainingFixedCharacterSet.count(card->characterId)) {
                    requiredDeck.push_back(card);
                } else {
                    flexibleDeck.push_back(card);
                }
            }
            std::sort(flexibleDeck.begin(), flexibleDeck.end(), strongerCard);
            deck = std::move(requiredDeck);
            for (const auto* card : flexibleDeck) {
                if (int(deck.size()) >= member) {
                    break;
                }
                deck.push_back(card);
            }
        } else {
            std::sort(deck.begin(), deck.end(), strongerCard);
            if (int(deck.size()) > member) {
                deck.resize(member);
            }
        }
    }

    for (const auto& card : fixedCards) {
        deck.push_back(&card);
    }
    for (const auto* card : deck) {
        deckCharacters.insert(card->characterId);
        deckCardIds.insert(card->cardId);
    }

    if (!deck.empty()) {
        current_score = evaluateDeck(deck);
        last_score = current_score;
    }

    if (member <= 0) {
        return;
    }

    // 挑战Live允许同角色卡牌上场，因此候选只需排除卡组中其它卡牌ID。
    // 预先记录每个ID在各角色桶中的出现次数，迭代时即可从桶大小扣除，
    // 无需再扫描并物化全部可替换卡牌。
    std::unordered_map<int, std::array<int, MAX_CID>> candidateCountsByCardId{};
    if (isChallengeLive) {
        candidateCountsByCardId.reserve(cardDetails.size());
        for (int i = 0; i < MAX_CID; ++i) {
            for (const auto* card : charaCardDetails[i]) {
                auto it = candidateCountsByCardId.try_emplace(
                    card->cardId,
                    std::array<int, MAX_CID>{}
                ).first;
                ++it->second[i];
            }
        }
    }

    while (true) {
        if (saInfo.isTimeout()) {
            break;
        }
        if (int(deck.size()) <= int(fixedCards.size())) {
            break;
        }

        int pos = std::uniform_int_distribution<int>(0, int(deck.size()) - int(fixedCards.size()) - 1)(rng);
        auto* old_card = deck[pos];

        std::array<int, MAX_CID> excludedCounts{};
        if (isChallengeLive) {
            for (const auto cardId : deckCardIds) {
                if (cardId == old_card->cardId) {
                    continue;
                }
                auto it = candidateCountsByCardId.find(cardId);
                if (it == candidateCountsByCardId.end()) {
                    continue;
                }
                for (int i = 0; i < MAX_CID; ++i) {
                    excludedCounts[i] += it->second[i];
                }
            }
        }

        // 保持原先按(characterId, 桶内下标)展开的顺序，仅以计数定位随机序号。
        std::array<int, MAX_CID> replaceableCardCounts{};
        int replaceableCardCount = 0;
        for (int i = 0; i < MAX_CID; ++i) {
            if (!isChallengeLive && remainingFixedCharacterSet.count(old_card->characterId) && i != old_card->characterId) {
                continue;
            }
            if (!isChallengeLive && i != old_card->characterId && deckCharacters.count(i)) {
                continue;
            }
            replaceableCardCounts[i] = int(charaCardDetails[i].size()) - excludedCounts[i];
            replaceableCardCount += replaceableCardCounts[i];
        }
        if (replaceableCardCount == 0) {
            break;
        }

        int ordinal = std::uniform_int_distribution<int>(0, replaceableCardCount - 1)(rng);
        const CardDetail* new_card = nullptr;
        for (int i = 0; i < MAX_CID; ++i) {
            if (ordinal >= replaceableCardCounts[i]) {
                ordinal -= replaceableCardCounts[i];
                continue;
            }
            if (!isChallengeLive) {
                new_card = charaCardDetails[i][ordinal];
                break;
            }
            for (const auto* card : charaCardDetails[i]) {
                if (card->cardId != old_card->cardId && deckCardIds.count(card->cardId)) {
                    continue;
                }
                if (ordinal == 0) {
                    new_card = card;
                    break;
                }
                --ordinal;
            }
            break;
        }

        deck[pos] = new_card;
        double new_score = evaluateDeck(deck);
        double delta = new_score - current_score;
        double accept_prob = delta > 0 ? 1.0 : std::exp(delta / std::max(temperature, 1e-12));

        if (std::uniform_real_distribution<double>(0.0, 1.0)(rng) < accept_prob) {
            deckCharacters.erase(old_card->characterId);
            deckCardIds.erase(old_card->cardId);
            deckCharacters.insert(new_card->characterId);
            deckCardIds.insert(new_card->cardId);
            last_score = current_score;
            current_score = new_score;
        } else {
            deck[pos] = old_card;
            last_score = current_score;
        }

        if (cfg.saDebug) {
            std::cerr << "sa iter: " << iter_num
                      << ", score: " << new_score
                      << ", last_score: " << last_score
                      << ", temp: " << temperature
                      << ", prob: " << accept_prob
                      << " no_impro_iter: " << no_improve_iter_num
                      << std::endl;
        }

        if (++iter_num >= cfg.saMaxIter) {
            break;
        }
        if (current_score <= last_score) {
            if (++no_improve_iter_num >= cfg.saMaxIterNoImprove) {
                break;
            }
        } else {
            no_improve_iter_num = 0;
        }

        // 时间检查每256次迭代做一次，避免每次迭代都读时钟（SA中占比可观）；
        // 仅当saMaxTimeMs是绑定约束时，终止最多延后256次迭代
        if ((iter_num & 255) == 0) {
            auto current_time = std::chrono::high_resolution_clock::now();
            auto elapsed_time = std::chrono::duration_cast<std::chrono::milliseconds>(current_time - start_time).count();
            if (elapsed_time > cfg.saMaxTimeMs) {
                break;
            }
        }
        temperature *= cfg.saCoolingRate;
    }
}
