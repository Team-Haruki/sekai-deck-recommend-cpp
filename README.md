# Haruki Sekai Deck Recommendation C++

Team Haruki's maintained fork of the C++ Project Sekai deck recommendation
engine. The previous C++ optimization project lives at
[NeuraXmy/sekai-deck-recommend-cpp](https://github.com/NeuraXmy/sekai-deck-recommend-cpp).
Some modifications are based on
[moe-sekai/sekai-deck-recommend-cpp](https://github.com/moe-sekai/sekai-deck-recommend-cpp).

This project provides Python bindings and a WebAssembly target for the Haruki
ecosystem, including the original brute-force search algorithm and additional
randomized / heuristic recommendation algorithms.

## Install Python package

Using uv:

```bash
uv add haruki-sekai-deck-recommend-cpp
```

To install into the current Python environment:

```bash
uv pip install haruki-sekai-deck-recommend-cpp
```

pip is still supported for users who are not using uv:

```bash
pip install haruki-sekai-deck-recommend-cpp
```

## Install from source

### Prerequisites

- CMake ≥ 3.15
- C++20 compatible compiler (GCC/Clang/MSVC)
- Python 3.10+ with development headers
- uv (recommended; pip workflows are also supported)

### Steps

```bash
# Clone with submodules
git clone --recursive https://github.com/Team-Haruki/sekai-deck-recommend-cpp.git
cd sekai-deck-recommend-cpp

# Create a local virtual environment and install the package in editable mode
uv venv
uv pip install -e . -v

# Smoke test the Python binding
uv run python -c "import sekai_deck_recommend_cpp"
```

If you are not using uv, `pip install -e . -v` remains supported.

## Usage

```python
from sekai_deck_recommend_cpp import (
    SekaiDeckRecommend, 
    DeckRecommendOptions,
    DeckRecommendSingleCardConfig,
)
   
sekai_deck_recommend = SekaiDeckRecommend()

sekai_deck_recommend.update_masterdata("base/dir/of/masterdata", "jp")
sekai_deck_recommend.update_musicmetas("file/path/of/musicmetas.json", "jp")

options = DeckRecommendOptions()

# optimizing target in ["score", "power", "skill", "bonus"], default is "score"
options.target = "score"

# one of ["dfs", "ga", "dfs_ga", "rl", "sa", "xbb"], default is "ga"
# ("dfs" for challenge live types).
#   dfs    - exact branch-and-bound; for score target on marathon/banner events
#            and challenge live it completes the full card pool in ~100ms with
#            provably optimal results (give world bloom / mysekai a timeout_ms)
#   rl     - lowest latency (~30ms) with learned cross-request warm starts;
#            recommended for high-throughput services
#   dfs_ga - adaptive: exact DFS result when it completes in budget,
#            GA refinement otherwise
#   xbb    - exact branch-and-bound over attribute/unit contexts; returns the
#            exact top-`limit` decks (ties at the last place may differ),
#            usually within a few milliseconds; not for bonus_list targets
#   ga     - genetic algorithm baseline; sa - legacy simulated annealing
options.algorithm = "ga"   

options.region = "jp"
options.user_data_file_path = "user/data/file/path.json"
options.live_type = "multi"
options.music_id = 74
options.music_diff = "expert"
options.event_id = 160
# a list of DeckRecommendSingleCardConfig objects (plain dicts are not accepted
# here; build them with from_dict or set attributes on a new instance)
options.single_card_configs = [
    DeckRecommendSingleCardConfig.from_dict({
        "card_id": 12345,
        "level": 60,
        "skill_level": 4,
        "master_rank": 5,
        "episode_read_count": 2,
        "canvas": True,
    })
]

result = sekai_deck_recommend.recommend(options)
```

For more details of options, please refer the docstring of `sekai_deck_recommend.DeckRecommendOptions`

### Exact live score

`calculate_exact_live` (Python) / `calculateExactLive` (wasm) scores a parsed
chart note by note as an all-PERFECT play, with the game's formula and float32
rounding:

```python
detail = sekai_deck_recommend.calculate_exact_live(
    "jp", 300000, [120, 100, 100, 100, 100, 120], "solo", music_score_json,
    play_level=30,
)
detail["total"], detail["notes"][0]["score"]
```

- `skills` are score-up percentages, one per skill event in chart order
  (100 = +100%). Overlapping skills add up. In multi live each entry is the
  aggregate rate of one activation: the leader's rate plus 20% of each other
  member's.
- `play_level` is the chart's level. The base score is multiplied by
  `1 + (play_level - 5) * 0.005`; without it the factor stays 1, which is lower
  than the game's score for a chart above level 5.
- In multi live, Fever multiplies a note's score by 1.5, and `active_bonus`
  (Praise) adds five times `floor(0.015 * room power)`. `multi_sum_power` is the
  room power and defaults to five times `power`.

### Input limits

Both bindings (Python and wasm) reject invalid input with an exception instead
of crashing, and share these limits:

- user data: 256 MiB per string/file; each master data file or string: 512 MiB;
  music metas: 256 MiB; a music score JSON: 64 MiB; a wasm options JSON: 512 MiB
- `limit` in [1, 10000], `ga_options.pop_size` in [1, 1000000],
  `ga_options.parent_size` in [1, pop_size], `target_bonus_list` entries in
  [0, 100000]; floating-point options must be finite
- `calculate_exact_live` power in [1, 10000000], `play_level` in [1, 100]
- `update_*` / user-data loads are all-or-nothing: a failed load keeps the
  previously loaded data

## WebAssembly npm package

The WebAssembly npm package scaffold lives in
`npm/haruki-sekai-deck-recommend-cpp`. It publishes only the generated Embind
loader, the `.wasm` binary, JavaScript wrapper helpers, and TypeScript
declarations. Master data, music metas, and user data are intentionally loaded
by the application instead of being bundled into the npm package.

With `emsdk` activated:

```bash
emcmake cmake -S . -B build_wasm -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_wasm -j
cd npm/haruki-sekai-deck-recommend-cpp
npm pack
```

## Acknowledgments
- Original implementation by [xfl03/sekai-calculator](https://github.com/xfl03/sekai-calculator)
- Previous C++ optimization project by [NeuraXmy/sekai-deck-recommend-cpp](https://github.com/NeuraXmy/sekai-deck-recommend-cpp)
- Some modifications based on [moe-sekai/sekai-deck-recommend-cpp](https://github.com/moe-sekai/sekai-deck-recommend-cpp)
- JSON parsing and WebAssembly JSON payloads by [yyjson](https://github.com/ibireme/yyjson)
- Python bindings powered by [pybind11](https://github.com/pybind/pybind11)

## Performance & Concurrency

- `recommend_batch(options_list)` (Python) / `recommendBatch(jsonArray)` (wasm)
  runs multiple requests — different algorithms, musics or targets — in one
  call and returns results in input order.
- Engine-internal parallelism is opt-in via the `DECK_ENGINE_THREADS`
  environment variable or `set_engine_thread_count()` (default is fully
  serial and bit-identical to historical behavior). The Python `recommend`
  releases the GIL, so calls can also run concurrently from Python threads.
- The RL algorithm keeps cross-request warm starts in memory and can persist
  them across processes: set `DECK_RL_SEED_CACHE_FILE=<path>` (or
  `DECK_DATA_DIR=<dir>`, which stores `rl_seed_cache.tsv` inside it) to
  enable the on-disk cache, and `DECK_RL_SEED_CACHE_DISABLE=1` to turn the
  cache off entirely (used by the quality benchmarks).
- A pthreads wasm variant can be built with `-DSEKAI_WASM_THREADS=ON`
  (requires COOP/COEP headers for SharedArrayBuffer).
- Local benchmark / regression tooling lives in `tools/bench/` (see its
  README for the verification methodology used for performance changes).
