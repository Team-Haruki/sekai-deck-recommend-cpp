#include "mysekai-information/mysekai-event-calculator.h"

#include <cmath>

Score MysekaiEventCalculator::getDeckMysekaiEventPoint(const DeckDetail &deckDetail)
{
    // 公式来源：@SYLVIA0x0
    int power = deckDetail.power.total;
    double event_bonus = deckDetail.eventBonus.value_or(0) + deckDetail.supportDeckBonus.value_or(0);

    double power_bonus = 1 + (power / 450000.0);
    int power_steps = int(std::floor(power_bonus * 10 + 1e-6));
    power_bonus = power_steps / 10.0;

    int event_bonus_percent = int(std::floor(event_bonus + 1e-6));
    event_bonus = event_bonus_percent / 100.0;

    Score ret;
    // 烤森活动点数（分段）
    ret.mysekaiEventPoint = std::floor(power_bonus * (1 + event_bonus) + 1e-6) * 500;
    // 未分段的内部点数用于优化：power_bonus*(1+event_bonus)*500 = power_steps*(100+event_bonus_percent)/2，
    // 存×2的整数值，避免截断丢掉半点
    ret.mysekaiInternalPointX2 = power_steps * (100 + event_bonus_percent);
    return ret;
}

ScoreFunction MysekaiEventCalculator::getMysekaiEventPointFunction()
{
    return [this] (const MusicMeta &, const DeckDetail &deckDetail) {
        return this->getDeckMysekaiEventPoint(deckDetail);
    };
}
