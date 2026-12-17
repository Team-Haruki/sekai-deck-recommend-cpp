// Compiles the JSON-in / JSON-out Embind binding (src/sekai_deck_recommend_wasm.cpp)
// natively, so fuzzers and sanitizer drivers exercise the real option validation
// and dispatch code that wasm callers use (it mirrors the pybind11 binding's
// construct_options_from_py field by field).
//
// Include this header from exactly ONE translation unit per executable: it pulls
// in the binding .cpp (anonymous namespace) directly.
#pragma once

// Pre-include every header the binding uses, so they are all seen WITHOUT
// __EMSCRIPTEN__ (parallel-utils.h switches to a single-threaded build under it,
// which would be an ODR mismatch with the natively compiled engine).
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "area-item-recommend/area-item-recommend.h"
#include "common/collection-utils.h"
#include "common/common-enums.h"
#include "common/enum-maps.h"
#include "common/parallel-utils.h"
#include "data-provider/static-data.h"
#include "deck-recommend/challenge-live-deck-recommend.h"
#include "deck-recommend/event-deck-recommend.h"
#include "deck-recommend/mysekai-deck-recommend.h"
#include "live-score/live-exact-calculator.h"
#include "music-recommend/music-recommend.h"

#include "emscripten/bind.h"
#include "emscripten/emscripten.h"
#include "emscripten/val.h"

#define __EMSCRIPTEN__ 1
#define __EMSCRIPTEN_PTHREADS__ 1
#include "sekai_deck_recommend_wasm.cpp"
#undef __EMSCRIPTEN_PTHREADS__
#undef __EMSCRIPTEN__

#include <dirent.h>

namespace sekai_native {

using Engine = WasmSekaiDeckRecommend;
using UserDataHandle = WasmUserDataHandle;

inline const char* const kRegions[] = {"jp", "en", "tw", "kr", "cn"};

inline std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

inline std::string envOr(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : fallback;
}

// <dir>/<key>.json -> {key: contents}
inline std::map<std::string, std::string> readMasterdataDir(const std::string& dir) {
    std::map<std::string, std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) throw std::runtime_error("cannot open masterdata dir " + dir);
    while (dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
            out[name.substr(0, name.size() - 5)] = readFile(dir + "/" + name);
    }
    closedir(d);
    return out;
}

// Mongo-exported suites wrap the suite object in a one-element list.
inline std::string unwrapSuite(const std::string& text) {
    size_t i = text.find_first_not_of(" \t\r\n");
    if (i == std::string::npos || text[i] != '[') return text;
    auto doc = json_doc::parse(text, "suite");
    auto root = doc.root();
    if (!root.is_array() || root.size() == 0) return text;
    return dumpJson(root[0]);
}

inline void loadMasterdata(Engine& engine, const std::map<std::string, std::string>& files,
                           const std::string& region) {
    engine.updateMasterdataFromObject(emscripten::val::object(files), region);
}

// Synthetic fixture set committed under fuzz/data (see fuzz/make_seeds.py).
struct SyntheticData {
    std::map<std::string, std::string> masterdata;
    std::string musicmetas;
    std::string userdata;
};

inline std::string fuzzDataDir() {
#ifdef SEKAI_FUZZ_DATA_DIR
    return envOr("SEKAI_FUZZ_DATA_DIR", SEKAI_FUZZ_DATA_DIR);
#else
    return envOr("SEKAI_FUZZ_DATA_DIR", "fuzz/data");
#endif
}

inline void initStaticData() {
#ifdef SEKAI_STATIC_DATA_DIR
    setStaticDataDir(envOr("SEKAI_STATIC_DATA_DIR", SEKAI_STATIC_DATA_DIR));
#else
    setStaticDataDir(envOr("SEKAI_STATIC_DATA_DIR", "data"));
#endif
}

inline SyntheticData loadSynthetic() {
    std::string dir = fuzzDataDir();
    SyntheticData d;
    d.masterdata = readMasterdataDir(dir + "/masterdata");
    d.musicmetas = readFile(dir + "/musicmetas.json");
    d.userdata = readFile(dir + "/userdata.json");
    return d;
}

// SEKAI_FUZZ_VERBOSE=1 prints the readable errors harnesses swallow (seed triage).
inline void verbose(const std::exception& e) {
    static const bool on = std::getenv("SEKAI_FUZZ_VERBOSE") != nullptr;
    if (on) std::fprintf(stderr, "[expected error] %s\n", e.what());
}

// True when the options object names a server-side file; harnesses never let
// fuzzed input pick files to read (known issue #1, tracked separately).
inline bool namesUserDataFile(const json_view& opts) {
    return opts.is_object() && opts.contains("user_data_file_path") &&
           !opts["user_data_file_path"].is_null();
}

// Caps the work knobs (search iterations, wall-clock budgets) of an options
// object so one fuzz exec stays in the millisecond range. Only upper bounds are
// clamped: zero/negative/missing values still reach the binding's validation.
inline std::string clampWorkKnobs(const json_view& opts) {
    yyjson_mut_doc* m = yyjson_mut_doc_new(nullptr);
    if (!m) throw std::bad_alloc();
    std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> guard(m, yyjson_mut_doc_free);
    yyjson_mut_val* root = yyjson_val_mut_copy(m, opts.raw());
    yyjson_mut_doc_set_root(m, root);
    auto clamp = [](yyjson_mut_val* obj, const char* key, int64_t maxValue) {
        if (!obj || !yyjson_mut_is_obj(obj)) return;
        yyjson_mut_val* v = yyjson_mut_obj_get(obj, key);
        if (!v) return;
        if ((yyjson_mut_is_uint(v) && yyjson_mut_get_uint(v) > static_cast<uint64_t>(maxValue)) ||
            (yyjson_mut_is_sint(v) && yyjson_mut_get_sint(v) > maxValue) ||
            (yyjson_mut_is_real(v) && yyjson_mut_get_real(v) > static_cast<double>(maxValue)))
            yyjson_mut_set_sint(v, maxValue);
    };
    clamp(root, "timeout_ms", 100);
    yyjson_mut_val* ga = yyjson_mut_obj_get(root, "ga_options");
    clamp(ga, "max_iter", 30);
    clamp(ga, "max_no_improve_iter", 30);
    clamp(ga, "pop_size", 200);
    yyjson_mut_val* sa = yyjson_mut_obj_get(root, "sa_options");
    clamp(sa, "max_iter", 5000);
    clamp(sa, "max_no_improve_iter", 5000);
    clamp(sa, "time_limit_ms", 50);
    clamp(sa, "run_num", 2);
    size_t len = 0;
    char* out = yyjson_mut_write(m, YYJSON_WRITE_NOFLAG, &len);
    if (!out) throw std::runtime_error("clampWorkKnobs: write failed");
    std::string result(out, len);
    std::free(out);
    return result;
}

// One options object -> the binding entry point it names ("_entry", default
// "recommend"). Recommend calls without inline user data use the region's
// prebuilt user data handle (the deck-service / cached-userdata path).
inline std::string runEntry(Engine& engine, const std::string& optionsJson,
                            const std::map<std::string, UserDataHandle*>& handles) {
    auto doc = json_doc::parse(optionsJson, "options");
    json_view opts = doc.root();
    if (!opts.is_object()) throw std::invalid_argument("options must be an object");
    if (namesUserDataFile(opts)) return {};
    std::string entry = jsonOpt<std::string>(opts, "_entry").value_or("recommend");
    std::string clamped = clampWorkKnobs(opts);
    if (entry == "music") return engine.recommendMusic(clamped);
    if (entry == "exact_live") return engine.calculateExactLive(clamped);
    if (entry == "area_items") return engine.recommendAreaItems(clamped);
    if (entry == "wl_support") return engine.getWorldBloomSupportCards(clamped);
    if (entry == "batch") return engine.recommendBatch("[" + clamped + "," + clamped + "]");
    bool inlineUser = (opts.contains("user_data") && !opts["user_data"].is_null()) ||
                      (opts.contains("user_data_str") && !opts["user_data_str"].is_null());
    if (inlineUser) return engine.recommend(clamped);
    auto region = jsonOpt<std::string>(opts, "region").value_or("");
    auto it = handles.find(region);
    if (it == handles.end() || !it->second) return engine.recommend(clamped);  // reports the missing user data
    return engine.recommendWithUserData(clamped, *it->second);
}

}  // namespace sekai_native
