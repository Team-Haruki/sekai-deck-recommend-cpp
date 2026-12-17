// libFuzzer harness (a): userdata JSON parsing (UserData::loadFromString through
// the binding's createUserData), then a few cheap recommends against the parsed
// user data so card/area/honor/gate values flow into the calculators.
#include "common/native_binding.h"

namespace {
sekai_native::Engine* gEngine = nullptr;

const char* const kScenarios[] = {
    R"({"region":"jp","live_type":"multi","event_id":300,"music_id":1,"music_diff":"expert",
        "algorithm":"dfs","target":"score","limit":2,"timeout_ms":50})",
    R"({"region":"jp","live_type":"challenge","challenge_live_character_id":1,"music_id":1,
        "music_diff":"expert","algorithm":"dfs","limit":1,"timeout_ms":50})",
    R"({"region":"jp","live_type":"multi","world_bloom_finale_turn":3,"forcedLeaderCharacterId":1,
        "music_id":1,"music_diff":"expert","algorithm":"dfs","target":"power","limit":1,"timeout_ms":50})",
    R"({"region":"jp","live_type":"mysekai","event_id":202,"world_bloom_character_id":1,"music_id":1,
        "music_diff":"expert","algorithm":"dfs","limit":1,"timeout_ms":50})",
};
}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    setenv("DECK_RL_SEED_CACHE_DISABLE", "1", 0);
    sekai_native::initStaticData();
    auto data = sekai_native::loadSynthetic();
    gEngine = new sekai_native::Engine();
    sekai_native::loadMasterdata(*gEngine, data.masterdata, "jp");
    gEngine->updateMusicmetasFromString(data.musicmetas, "jp");
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string input(reinterpret_cast<const char*>(data), size);
    std::unique_ptr<sekai_native::UserDataHandle> handle;
    try {
        handle.reset(gEngine->createUserData(input, "jp"));
    } catch (const std::exception& e) {
        sekai_native::verbose(e);
        return 0;
    }
    for (const char* scenario : kScenarios) {
        try {
            gEngine->recommendWithUserData(scenario, *handle);
        } catch (const std::exception& e) {
            sekai_native::verbose(e);
        }
    }
    return 0;
}
