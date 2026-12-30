// libFuzzer harness (e): SUS chart text -> parser -> chart scoring. The first byte
// picks the frame rate and hit spread, the rest is the chart.
#include "live-score/chart-scorer.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string_view>

namespace {
void require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "fuzz_chart: %s\n", message);
    std::abort();
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size == 0) return 0;
    MicroTimingConfig timing{};
    timing.fps = 30 + (data[0] >> 4) * 14;
    timing.hitSigmaMs = data[0] & 15;
    try {
        ChartScorer scorer(parseSusChart({reinterpret_cast<const char*>(data) + 1, size - 1}), 30, timing);
        const SkillScoreUps scoreUps{120, 100, 80, 60, 40, 120};
        for (auto gain : {MicroGain::None, MicroGain::Expected, MicroGain::All}) {
            const auto meta = scorer.applyTo(MusicMeta{}, gain);
            require(std::isfinite(meta.base_score) && std::isfinite(meta.fever_score), "coefficient is not finite");
            for (double value : meta.skill_score_solo) require(std::isfinite(value) && value >= 0, "bad skill coefficient");
        }
        for (const auto& point : scorer.getMicroPoints())
            require(point.successRate >= 0 && point.successRate <= 1, "success rate out of range");
        require(scorer.getSoloScore(300000, scoreUps) >= 0, "negative score");
        require(scorer.getSoloMicroGain(300000, scoreUps, MicroGain::Expected)
            <= scorer.getSoloMicroGain(300000, scoreUps, MicroGain::All) + 1e-6, "expected gain above the maximum");
    } catch (const std::exception& e) {
        // A readable error is the expected outcome for bad input.
        if (std::getenv("SEKAI_FUZZ_VERBOSE")) std::fprintf(stderr, "%s\n", e.what());
    }
    return 0;
}
