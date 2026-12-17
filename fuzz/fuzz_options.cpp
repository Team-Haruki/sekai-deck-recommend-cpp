// libFuzzer harness (c): options JSON -> binding validation -> recommend (and the
// other JSON entry points, selected by "_entry") on the tiny synthetic card pool
// in fuzz/data. Work knobs are capped (see clampWorkKnobs) to keep execs fast.
#include "common/native_binding.h"

namespace {
sekai_native::Engine* gEngine = nullptr;
std::map<std::string, sekai_native::UserDataHandle*> gHandles;
}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    setenv("DECK_RL_SEED_CACHE_DISABLE", "1", 0);
    sekai_native::initStaticData();
    auto data = sekai_native::loadSynthetic();
    gEngine = new sekai_native::Engine();
    for (const char* region : sekai_native::kRegions) {
        sekai_native::loadMasterdata(*gEngine, data.masterdata, region);
        gEngine->updateMusicmetasFromString(data.musicmetas, region);
        gHandles[region] = gEngine->createUserData(data.userdata, region);
    }
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string input(reinterpret_cast<const char*>(data), size);
    try {
        sekai_native::runEntry(*gEngine, input, gHandles);
    } catch (const std::exception& e) {
        // A readable error is the expected outcome for bad input.
        sekai_native::verbose(e);
    }
    return 0;
}
