#include "deck-recommend/event-deck-recommend.h"

std::vector<RecommendDeck> EventDeckRecommend::recommendEventDeck(int eventId, int liveType, const DeckRecommendConfig &config, int specialCharacterId)
{
    auto eventConfig = eventService.getEventConfig(eventId, specialCharacterId);
    if (!eventConfig.eventType) {
        throw std::runtime_error("Event type not found for " + std::to_string(eventId));
    }

    // 5v5 外部参数传入统一liveType为multi 内部计算时改为cheerful
    if (eventConfig.eventType == Enums::EventType::cheerful && liveType == Enums::LiveType::multi_live) {
        liveType = Enums::LiveType::cheerful_live;
    }

    auto cfg = config;
    if (eventConfig.isWorldBloomFinale && specialCharacterId > 0 && !cfg.forcedLeaderCharacterId.has_value()) {
        cfg.forcedLeaderCharacterId = specialCharacterId;
    }

    const auto& userCards = dataProvider.userData->userCards;
    return baseRecommend.recommendHighScoreDeck(userCards,
        this->eventCalculator.getEventPointFunction(
            liveType, 
            eventConfig.eventType,
            cfg.liveSkillOrder,
            cfg.specificSkillOrder,
            cfg.multiTeammateScoreUp,
            cfg.multiTeammatePower
        ), 
        cfg,
        liveType, 
        eventConfig,
        [&, liveType](const DeckDetail& deck, double eventRate, int liveScore) {
            return this->eventCalculator.getDeckEventPoint(deck, eventRate, liveType, eventConfig.eventType, liveScore);
        }
    );
}
