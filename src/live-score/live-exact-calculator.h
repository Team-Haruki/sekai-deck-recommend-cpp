#ifndef LIVE_EXACT_CALCULATOR_H
#define LIVE_EXACT_CALCULATOR_H

#include "common/music-score.h"
#include "data-provider/data-provider.h"

struct LiveExactNoteDetail {
    double noteCoefficient = 0.0;
    double comboCoefficient = 0.0;
    double judgeCoefficient = 1.0;
    std::vector<double> effectBonuses;
    double score = 0.0;
};

struct LiveExactDetail {
    double total = 0.0;
    double activeBonus = 0.0;
    std::vector<LiveExactNoteDetail> notes;
};

struct IngameEffectDetail {
    double startTime = 0.0;
    double endTime = 0.0;
    double effect = 0.0;
};

class LiveExactCalculator {
    DataProvider dataProvider;

    std::vector<IngameEffectDetail> getSkillDetails(
        const std::vector<double>& skills,
        const std::vector<MusicNoteBase>& musicSkills
    ) const;

    std::optional<IngameEffectDetail> getFeverDetail(const MusicScore& musicScore) const;

public:
    LiveExactCalculator(const DataProvider& dataProvider) : dataProvider(dataProvider) {}

    /**
     * Calculate the all-PERFECT score of a parsed chart note by note, as the game does.
     *
     * skills[i] is the score-up percentage of the i-th skill event (100 = +100%). Overlapping
     * skills add up; Fever multiplies the finished note score by 1.5. In multi live an entry is
     * the aggregate rate of one activation (leader plus 20% of each other member).
     * Without playLevel the level factor 1 + (playLevel - 5) * 0.005 is left at 1.
     */
    LiveExactDetail calculate(
        int power,
        const std::vector<double>& skills,
        int liveType,
        const MusicScore& musicScore,
        int multiSumPower = 0,
        const std::optional<MusicScore>& feverMusicScore = std::nullopt,
        const std::optional<int>& playLevel = std::nullopt
    );
};

#endif // LIVE_EXACT_CALCULATOR_H
