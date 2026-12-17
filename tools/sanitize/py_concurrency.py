#!/usr/bin/env python3
"""Concurrency stress for the Python binding, meant to run under a TSan build.

    SEKAI_BINDING_DIR=build/sec-tsan python tools/sanitize/py_concurrency.py [--threads 6] [--rounds 3]

Threads share ONE SekaiDeckRecommend and ONE DeckRecommendUserData (recommend
releases the GIL, so this is real parallelism even on a GIL build and mirrors
free-threaded callers), while other threads parse fresh user data carrying
first-time-seen enum strings, run recommend_batch with engine threads > 1, and
reload masterdata / music metas on the same engine. Uses the synthetic data in
fuzz/data, or with --fixtures the local tools/bench fixtures (SEKAI_BENCH_* env
vars, never committed). Exit code 1 if any call raised unexpectedly.

On macOS a sanitized extension needs the clang runtime preloaded, see
tools/sanitize/run_python.sh.
"""
import argparse
import glob
import json
import os
import sys
import threading
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, os.environ.get("SEKAI_BINDING_DIR", str(REPO / "build" / "native")))
import sekai_deck_recommend as m  # noqa: E402

os.environ.setdefault("DECK_RL_SEED_CACHE_DISABLE", "1")
m.init_data_path(str(REPO / "data"))
DATA = REPO / "fuzz" / "data"
MASTER = {Path(p).stem: Path(p).read_text() for p in glob.glob(str(DATA / "masterdata" / "*.json"))}
METAS = (DATA / "musicmetas.json").read_text()
USER = json.loads((DATA / "userdata.json").read_text())

SCENARIOS = [
    {"live_type": "multi", "event_id": 300, "algorithm": alg, "target": "score"}
    for alg in ("dfs", "ga", "dfs_ga", "rl", "sa", "xbb")
] + [
    {"live_type": "cheerful", "event_id": 301, "algorithm": "ga"},
    {"live_type": "multi", "event_id": 202, "world_bloom_character_id": 1, "algorithm": "dfs"},
    {"live_type": "multi", "world_bloom_finale_turn": 3, "forcedLeaderCharacterId": 1, "algorithm": "dfs"},
    {"live_type": "challenge", "challenge_live_character_id": 1, "algorithm": "dfs"},
    {"live_type": "mysekai", "event_id": 300, "algorithm": "dfs"},
    {"live_type": "multi", "event_me_unit": "idol", "target": "power", "algorithm": "dfs"},
]


MUSIC_ID = 1


def use_fixtures():
    """Swap the synthetic data for the local benchmark fixtures."""
    global MASTER, METAS, USER, SCENARIOS, MUSIC_ID
    sys.path.insert(0, str(REPO / "tools" / "bench"))
    import common  # noqa: PLC0415

    md = Path(common.masterdata_dir())
    MASTER = {p.stem: p.read_text() for p in md.glob("*.json")}
    METAS = Path(os.environ.get("SEKAI_BENCH_MUSICMETAS", REPO.parent / "music_metas.json")).read_text()
    with common.userdata_path() as path:
        USER = json.loads(Path(path).read_text())
    marathon, wl_event, wl_char = common.detect_events()
    MUSIC_ID = common.MUSIC_ID
    for sc in SCENARIOS:
        if sc.get("event_id") == 300:
            sc["event_id"] = marathon
        elif sc.get("event_id") == 202:
            sc["event_id"], sc["world_bloom_character_id"] = wl_event, wl_char
        elif sc.get("event_id") == 301:
            sc.pop("event_id")
            sc["event_type"] = "cheerful_carnival"
            sc["event_attr"], sc["event_unit"] = "cute", "idol"


def options(scenario, user=None, **extra):
    o = {"region": "jp", "music_id": MUSIC_ID, "music_diff": "expert", "limit": 5, "timeout_ms": 200,
         "ga_options": {"seed": 7}, "sa_options": {"seed": 7}, **scenario, **extra}
    if scenario.get("algorithm") != "sa":
        o.pop("sa_options")
    opts = m.DeckRecommendOptions.from_dict(o)
    if user is not None:
        opts.user_data = user
    return opts


def novel_user(tag):
    u = json.loads(json.dumps(USER))
    card = u["userCards"][0]
    card["specialTrainingStatus"] = f"novel_status_{tag}"
    card["defaultImage"] = f"novel_image_{tag}"
    for ep in card.get("episodes", []):
        ep["scenarioStatus"] = f"novel_scenario_{tag}"
    return json.dumps(u).encode()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--threads", type=int, default=6)
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--fixtures", action="store_true", help="use the local tools/bench fixtures")
    args = ap.parse_args()
    if args.fixtures:
        use_fixtures()

    engine = m.SekaiDeckRecommend()
    engine.update_masterdata_from_strings(MASTER, "jp")
    engine.update_musicmetas_from_string(METAS, "jp")
    shared_user = m.DeckRecommendUserData()
    shared_user.load_from_bytes(json.dumps(USER).encode())

    errors = []
    barrier = threading.Barrier(args.threads)

    def worker(tid):
        barrier.wait()
        for r in range(args.rounds):
            for i, sc in enumerate(SCENARIOS):
                try:
                    kind = (tid + i + r) % 5
                    if kind == 0:
                        engine.recommend(options(sc, user_data_str=novel_user(f"{tid}_{r}_{i}")))
                    elif kind == 1 and tid == 0:
                        m.set_engine_thread_count(4)
                        engine.recommend_batch([options(sc, shared_user),
                                                options(SCENARIOS[(i + 1) % len(SCENARIOS)], shared_user)])
                    elif kind == 2 and tid == 1:
                        engine.update_masterdata_from_strings(MASTER, "jp")
                        engine.update_musicmetas_from_string(METAS, "jp")
                    else:
                        engine.recommend(options(sc, shared_user))
                except Exception as e:  # noqa: BLE001
                    errors.append(f"t{tid} {sc}: {type(e).__name__}: {e}")
        m.set_engine_thread_count(1)

    threads = [threading.Thread(target=worker, args=(t,)) for t in range(args.threads)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    for e in errors:
        print("FAIL", e)
    print(f"py_concurrency: {args.threads} threads x {args.rounds} rounds x {len(SCENARIOS)} scenarios, "
          f"{len(errors)} errors")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
