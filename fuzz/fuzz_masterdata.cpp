// libFuzzer harness (b): masterdata parsing. Input = <1 selector byte><file body>.
// The selector picks which masterdata file (sorted key order, see
// fuzz/make_seeds.py) is replaced by the body; every other file comes from the
// synthetic set. A successful load is followed by one cheap recommend (scenario
// also chosen by the selector) so parsed values reach the calculators.
#include "common/native_binding.h"

namespace {
sekai_native::Engine* gEngine = nullptr;
std::map<std::string, std::string>* gBase = nullptr;
std::vector<std::string>* gKeys = nullptr;
std::vector<std::string>* gScenarios = nullptr;
}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    setenv("DECK_RL_SEED_CACHE_DISABLE", "1", 0);
    sekai_native::initStaticData();
    auto data = sekai_native::loadSynthetic();
    gEngine = new sekai_native::Engine();
    gEngine->updateMusicmetasFromString(data.musicmetas, "jp");
    gBase = new std::map<std::string, std::string>(data.masterdata);
    gKeys = new std::vector<std::string>();
    for (const auto& [k, _] : *gBase) gKeys->push_back(k);
    const std::string user = ",\"user_data\":" + data.userdata + "}";
    gScenarios = new std::vector<std::string>{
        R"({"region":"jp","live_type":"multi","event_id":300,"music_id":1,"music_diff":"expert","algorithm":"dfs","limit":2,"timeout_ms":50)",
        R"({"region":"jp","live_type":"multi","world_bloom_finale_turn":3,"forcedLeaderCharacterId":1,"music_id":1,"music_diff":"expert","algorithm":"dfs","target":"power","limit":1,"timeout_ms":50)",
        R"({"region":"jp","live_type":"cheerful","event_id":301,"music_id":1,"music_diff":"expert","algorithm":"ga","ga_options":{"seed":1,"max_iter":3,"pop_size":20},"limit":1,"timeout_ms":50)",
        R"({"region":"jp","live_type":"mysekai","event_id":202,"world_bloom_character_id":1,"music_id":1,"music_diff":"expert","algorithm":"dfs","limit":1,"timeout_ms":50)",
    };
    for (auto& s : *gScenarios) s += user;
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1) return 0;
    const size_t selector = data[0];
    std::map<std::string, std::string> files = *gBase;
    files[(*gKeys)[selector % gKeys->size()]] = std::string(reinterpret_cast<const char*>(data + 1), size - 1);
    try {
        sekai_native::loadMasterdata(*gEngine, files, "jp");
    } catch (const std::exception& e) {
        sekai_native::verbose(e);
        return 0;
    }
    try {
        gEngine->recommend((*gScenarios)[(selector / gKeys->size()) % gScenarios->size()]);
    } catch (const std::exception& e) {
        sekai_native::verbose(e);
    }
    return 0;
}
