// Sanitizer driver: runs representative recommend calls through the real JSON
// binding (src/sekai_deck_recommend_wasm.cpp compiled natively, see
// fuzz/common/native_binding.h), first sequentially (ASan/UBSan smoke), then
// concurrently in the two shapes production uses:
//
//   pool    one engine per thread, each loaded from the same files
//           (deck-service EnginePool slots); inline user data carrying
//           first-time-seen enum strings, so global enum-map inserts race with
//           lookups on other threads.
//   shared  one engine and ONE cached user data handle used by every thread
//           (free-threaded Python / recommend_batch / deck-service cached
//           userdata), plus recommendBatch with engine threads > 1.
//
// Usage (run from the repo root, or pass --static-data):
//   engine_stress [--masterdata DIR --musicmetas FILE --userdata FILE]
//                 [--threads N] [--iterations M] [--phases seq,pool,shared]
// Without fixture flags it uses the synthetic set in fuzz/data. Exit code is
// non-zero when any scenario throws during the sequential phase (synthetic
// scenarios are all expected to succeed) or a concurrent call fails.
#include "common/native_binding.h"

#include <atomic>
#include <thread>

namespace {

struct Args {
    std::string masterdata, musicmetas, userdata, staticData;
    int threads = 4;
    int iterations = 2;
    std::string phases = "seq,pool,shared";
};

struct EventIds {
    int marathon = 300, cheerful = 301, wlEvent = 202, wlChar = 1, musicId = 1;
    std::string musicDiff = "expert";
};

double nowMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Newest real marathon / cheerful / WL chapter, like tools/bench/common.py.
EventIds detectEvents(const std::map<std::string, std::string>& md) {
    EventIds ids;
    auto events = json_doc::parse(md.at("events"), "events");
    int marathon = 0, cheerful = 0;
    for (const auto& e : events.root()) {
        int id = e.value("id", 0);
        std::string type = e.value("eventType", "");
        if (id >= 1000) continue;
        if (type == "marathon") marathon = std::max(marathon, id);
        if (type == "cheerful_carnival") cheerful = std::max(cheerful, id);
    }
    if (marathon) ids.marathon = marathon;
    if (cheerful) ids.cheerful = cheerful;
    auto wls = json_doc::parse(md.at("worldBlooms"), "worldBlooms");
    int wlEvent = 0, wlChar = 0;
    for (const auto& w : wls.root()) {
        int ev = w.value("eventId", 0);
        if (ev < 1000 && w.value("worldBloomChapterType", "") == "game_character" && ev > wlEvent) {
            wlEvent = ev;
            wlChar = w.value("gameCharacterId", 0);
        }
    }
    if (wlEvent) {
        ids.wlEvent = wlEvent;
        ids.wlChar = wlChar;
    }
    return ids;
}

std::vector<std::string> scenarios(const EventIds& ids) {
    auto base = [&](const std::string& rest) {
        return "{\"region\":\"jp\",\"music_id\":" + std::to_string(ids.musicId) + ",\"music_diff\":\"" +
               ids.musicDiff + "\",\"limit\":5,\"timeout_ms\":300," + rest + "}";
    };
    const std::string seeds = R"("ga_options":{"seed":7},"sa_options":{"seed":7})";
    const std::string m = std::to_string(ids.marathon);
    std::vector<std::string> out;
    for (const char* alg : {"dfs", "ga", "dfs_ga", "rl", "sa", "xbb"})
        out.push_back(base(R"("live_type":"multi","target":"score","event_id":)" + m +
                           R"(,"algorithm":")" + alg + "\"," + seeds));
    out.push_back(base(R"("live_type":"solo","target":"skill","algorithm":"xbb","event_id":)" + m));
    out.push_back(base(R"("live_type":"auto","target":"power","algorithm":"dfs","event_id":)" + m));
    out.push_back(base(R"("live_type":"cheerful","algorithm":"ga","event_id":)" + std::to_string(ids.cheerful) + "," + seeds));
    out.push_back(base(R"("live_type":"multi","algorithm":"dfs","target":"bonus","target_bonus_list":[50,100,150],"event_id":)" + m));
    out.push_back(base(R"("live_type":"multi","algorithm":"dfs","event_id":)" + std::to_string(ids.wlEvent) +
                       R"(,"world_bloom_character_id":)" + std::to_string(ids.wlChar)));
    out.push_back(base(R"("live_type":"multi","algorithm":"dfs","world_bloom_finale_turn":3,"forcedLeaderCharacterId":1)"));
    out.push_back(base(R"("live_type":"challenge","challenge_live_character_id":1,"algorithm":"dfs")"));
    out.push_back(base(R"("live_type":"challenge_auto","challenge_live_character_id":1,"algorithm":"rl")"));
    out.push_back(base(R"("live_type":"mysekai","algorithm":"dfs","event_id":)" + m));
    out.push_back(base(R"("live_type":"multi","event_me_unit":"idol","target":"power","algorithm":"dfs")"));
    return out;
}

// Same user data with a per-call unique enum spelling on the first card, so the
// parse inserts into the global enum maps while other threads look values up.
std::string withNovelEnums(const std::string& userdata, int tag) {
    auto doc = json_doc::parse(userdata, "userdata");
    std::string s = dumpJson(doc.root());
    const std::string novel = "novel_status_" + std::to_string(tag);
    for (const char* key : {"\"specialTrainingStatus\":\"", "\"defaultImage\":\"", "\"scenarioStatus\":\""}) {
        size_t at = s.find(key);
        if (at == std::string::npos) continue;
        at += std::strlen(key);
        size_t end = s.find('"', at);
        s.replace(at, end - at, novel);
    }
    return s;
}

std::string inlineUser(const std::string& options, const std::string& userdata) {
    return options.substr(0, options.size() - 1) + ",\"user_data\":" + userdata + "}";
}

std::string summarize(const std::string& resultJson) {
    auto doc = json_doc::parse(resultJson, "result");
    auto decks = doc.root()["decks"];
    if (!decks.is_array() || decks.size() == 0) return "decks=0";
    auto top = decks[0];
    std::string s = "decks=" + std::to_string(decks.size()) + " score=" + std::to_string(top.value("score", 0)) +
                    " power=" + std::to_string(top.value("total_power", 0));
    return s;
}

struct Fixture {
    std::map<std::string, std::string> masterdata;
    std::string musicmetas, userdata;
};

void loadEngine(sekai_native::Engine& e, const Fixture& f) {
    sekai_native::loadMasterdata(e, f.masterdata, "jp");
    e.updateMusicmetasFromString(f.musicmetas, "jp");
}

}  // namespace

int main(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        std::string k = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument("missing value for " + k);
            return argv[++i];
        };
        if (k == "--masterdata") a.masterdata = next();
        else if (k == "--musicmetas") a.musicmetas = next();
        else if (k == "--userdata") a.userdata = next();
        else if (k == "--static-data") a.staticData = next();
        else if (k == "--threads") a.threads = std::stoi(next());
        else if (k == "--iterations") a.iterations = std::stoi(next());
        else if (k == "--phases") a.phases = next();
        else {
            std::fprintf(stderr, "unknown argument %s\n", k.c_str());
            return 2;
        }
    }
    setenv("DECK_RL_SEED_CACHE_DISABLE", "1", 0);
    if (!a.staticData.empty()) setStaticDataDir(a.staticData);
    else sekai_native::initStaticData();

    Fixture f;
    EventIds ids;
    bool synthetic = a.masterdata.empty();
    if (synthetic) {
        auto s = sekai_native::loadSynthetic();
        f = {s.masterdata, s.musicmetas, s.userdata};
    } else {
        f.masterdata = sekai_native::readMasterdataDir(a.masterdata);
        f.musicmetas = sekai_native::readFile(a.musicmetas);
        f.userdata = sekai_native::unwrapSuite(sekai_native::readFile(a.userdata));
        ids = detectEvents(f.masterdata);
        ids.musicId = 74;
    }
    // Normalize the user data to compact JSON once (it is spliced into options).
    f.userdata = dumpJson(json_doc::parse(f.userdata, "userdata").root());
    auto list = scenarios(ids);
    std::printf("engine_stress: %s data, %zu scenarios, marathon=%d wl=%d/%d\n", synthetic ? "synthetic" : "fixture",
                list.size(), ids.marathon, ids.wlEvent, ids.wlChar);
    auto has = [&](const char* p) { return a.phases.find(p) != std::string::npos; };
    int failures = 0;

    sekai_native::Engine shared;
    loadEngine(shared, f);
    std::unique_ptr<sekai_native::UserDataHandle> handle(shared.createUserData(f.userdata, "jp"));

    if (has("seq")) {
        for (const auto& opts : list) {
            double t0 = nowMs();
            try {
                auto r = shared.recommendWithUserData(opts, *handle);
                std::printf("  seq ok   %7.1fms %s  %s\n", nowMs() - t0, summarize(r).c_str(), opts.c_str());
            } catch (const std::exception& e) {
                ++failures;
                std::printf("  seq FAIL %7.1fms %s  %s\n", nowMs() - t0, e.what(), opts.c_str());
            }
        }
    }

    std::atomic<int> concurrentFailures{0};
    if (has("pool")) {
        double t0 = nowMs();
        std::vector<std::thread> threads;
        for (int t = 0; t < a.threads; ++t) {
            threads.emplace_back([&, t] {
                sekai_native::Engine own;
                loadEngine(own, f);
                for (int it = 0; it < a.iterations; ++it) {
                    for (size_t i = 0; i < list.size(); ++i) {
                        const auto& opts = list[(i + t) % list.size()];
                        try {
                            if ((i + it) % 3 == 0)
                                own.recommend(inlineUser(opts, withNovelEnums(f.userdata, t * 100000 + it * 1000 + int(i))));
                            else {
                                std::unique_ptr<sekai_native::UserDataHandle> h(own.createUserData(f.userdata, "jp"));
                                own.recommendWithUserData(opts, *h);
                            }
                        } catch (const std::exception& e) {
                            ++concurrentFailures;
                            std::printf("  pool FAIL t%d %s\n", t, e.what());
                        }
                    }
                }
            });
        }
        for (auto& th : threads) th.join();
        std::printf("pool phase: %d threads x %d iterations in %.0fms\n", a.threads, a.iterations, nowMs() - t0);
    }

    if (has("shared")) {
        double t0 = nowMs();
        std::vector<std::thread> threads;
        for (int t = 0; t < a.threads; ++t) {
            threads.emplace_back([&, t] {
                for (int it = 0; it < a.iterations; ++it) {
                    for (size_t i = 0; i < list.size(); ++i) {
                        const auto& opts = list[(i * 7 + t) % list.size()];
                        try {
                            if (t == 0 && i % 4 == 0) {
                                setEngineThreadCount(4);
                                shared.recommendBatchWithUserData("[" + opts + "," + list[(i + 1) % list.size()] + "]", *handle);
                            } else {
                                shared.recommendWithUserData(opts, *handle);
                            }
                        } catch (const std::exception& e) {
                            ++concurrentFailures;
                            std::printf("  shared FAIL t%d %s\n", t, e.what());
                        }
                    }
                }
            });
        }
        for (auto& th : threads) th.join();
        setEngineThreadCount(1);
        std::printf("shared phase: %d threads x %d iterations in %.0fms\n", a.threads, a.iterations, nowMs() - t0);
    }

    failures += concurrentFailures.load();
    std::printf("engine_stress: %s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
