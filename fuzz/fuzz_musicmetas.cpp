// libFuzzer harness (d): music metas parsing (MusicMetas::loadFromString via the
// binding), then a recommend, a music recommendation over all metas and an
// exact-live calculation that consume the parsed metas.
#include "common/native_binding.h"

namespace {
sekai_native::Engine* gEngine = nullptr;
sekai_native::UserDataHandle* gHandle = nullptr;

const char* const kRecommend =
    R"({"region":"jp","live_type":"multi","event_id":300,"music_id":1,"music_diff":"expert",
        "algorithm":"dfs","limit":2,"timeout_ms":50})";
const char* const kRecommendSolo =
    R"({"region":"jp","live_type":"solo","event_id":300,"music_id":2,"music_diff":"master",
        "algorithm":"xbb","target":"skill","limit":1,"timeout_ms":50})";
const char* const kMusic =
    R"({"region":"jp","live_type":"multi","event_id":300,"deck":{"total_power":250000,
        "event_bonus_rate":100,"multi_live_score_up":1.5,"cards":[
        {"card_id":1,"level":2,"skill_level":1,"total_power":50000,"skill_score_up":100},
        {"card_id":2,"level":2,"skill_level":1,"total_power":50000,"skill_score_up":80},
        {"card_id":3,"level":2,"skill_level":1,"total_power":50000,"skill_score_up":60},
        {"card_id":4,"level":2,"skill_level":1,"total_power":50000,"skill_score_up":40},
        {"card_id":5,"level":2,"skill_level":1,"total_power":50000,"skill_score_up":20}]}})";
}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    setenv("DECK_RL_SEED_CACHE_DISABLE", "1", 0);
    sekai_native::initStaticData();
    auto data = sekai_native::loadSynthetic();
    gEngine = new sekai_native::Engine();
    sekai_native::loadMasterdata(*gEngine, data.masterdata, "jp");
    gEngine->updateMusicmetasFromString(data.musicmetas, "jp");
    gHandle = gEngine->createUserData(data.userdata, "jp");
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string input(reinterpret_cast<const char*>(data), size);
    try {
        gEngine->updateMusicmetasFromString(input, "jp");
    } catch (const std::exception& e) {
        sekai_native::verbose(e);
        return 0;
    }
    for (const char* opts : {kRecommend, kRecommendSolo}) {
        try {
            gEngine->recommendWithUserData(opts, *gHandle);
        } catch (const std::exception& e) {
            sekai_native::verbose(e);
        }
    }
    try {
        gEngine->recommendMusic(kMusic);
    } catch (const std::exception& e) {
        sekai_native::verbose(e);
    }
    return 0;
}
