# Copilot Instructions

Treat this repository as production C++ scoring code for Project Sekai deck
recommendation and live calculation. The same engineering rules also live in
`AGENTS.md` (the single source of truth; `CLAUDE.md` only points there) — keep
both files in sync when changing guidance.

## Project Context

- Core language: C++20.
- Bindings: Python extension via pybind11 and WebAssembly via Embind.
- Package names: PyPI and npm both use `haruki-sekai-deck-recommend-cpp`.
- JSON: yyjson handles masterdata, music metas, userdata parsing, and wasm
  JSON-in / JSON-out binding payloads.
- Upstream credits include the previous C++ optimization project
  [NeuraXmy/sekai-deck-recommend-cpp](https://github.com/NeuraXmy/sekai-deck-recommend-cpp)
  and modifications based on
  [moe-sekai/sekai-deck-recommend-cpp](https://github.com/moe-sekai/sekai-deck-recommend-cpp).
- Downstream runtime: Team Haruki `deck-service` builds this repository and
  calls it through a C/Rust FFI bridge.

## Work Safely

- Keep changes narrow and calculation-focused.
- Treat production userdata as object/dictionary shaped. Compact arrays can
  appear in Mongo-exported local fixtures, but they are not the runtime API
  contract.
- Do not rewrite scoring, event bonus, support deck, or skill order logic unless
  the task explicitly requires it.
- Avoid changing static data in `data/` unless the task is about static data.
  `data/rl_seed_cache.tsv` is a runtime-generated RL warm-start cache
  (written when `DECK_DATA_DIR` or `DECK_RL_SEED_CACHE_FILE` is set). Only the
  default `data/rl_seed_cache.tsv` path is gitignored; add any custom
  in-repository cache path to `.gitignore`, and never commit generated cache
  files.
- Prefer clear validation errors for malformed options and missing userdata.

## Important Paths

- `src/live-score/`: live score, skill order, and timing calculations.
- `src/deck-recommend/`: deck recommendation algorithms and result updates.
- `src/deck-information/`: fixed deck services and deck detail calculation.
- `src/card-information/`: card power, skill, and image state calculation.
- `src/data-provider/`: masterdata/music meta/userdata loading.
- `src/user-data/`: userdata parsers used by downstream services.
- `src/sekai_deck_recommend.cpp`: Python binding entry point.

## Build Checks

```bash
pip install -e . -v
python -c "import sekai_deck_recommend_cpp"
```

For deck-service integration changes, also run from the sibling repo:

```bash
cd ../deck-service
cargo check
cargo build
```

For the WebAssembly target (Embind binding, browser/Worker), with `emsdk`
activated:

```bash
mkdir build_wasm && cd build_wasm
emcmake cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j
```

Two parallel binding files live in `src/`: `sekai_deck_recommend.cpp`
(pybind11) and `sekai_deck_recommend_wasm.cpp` (Embind, JSON-in / JSON-out).
deck-service uses neither; it builds the engine sources with its own C bridge
(`cpp_bridge/deck_recommend_c.cpp`). Option validation is duplicated across all
three; keep them in sync when adding a field.

The npm package scaffold lives in `npm/haruki-sekai-deck-recommend-cpp`. Do not
bundle masterdata, music metas, or user data into the npm package; the
application provides them at runtime. Local benchmark fixtures default to
`./haruki-sekai-master/master` and `./collections.suite.json` inside the repo
(gitignored) and `../music_metas.json` beside it (see `tools/bench/common.py`);
do not commit those fixture files.

CI (`ci.yml`) and releases (`release.yml`) reuse the shared
`seiunx-dev/ci-templates` (`@v1`) where a template fits; cibuildwheel and emsdk
stay in the callers. A tag push gates on `pyproject.toml` + npm `package.json`
and `CI OK`, builds PyPI wheels, the sdist and the npm wasm package, then
publishes. PyPI and npm publishing use Trusted Publishing/OIDC through the
`pypi-publish` and `npm-publish` environments; PyPI publishing downloads only
the `release-wheels-*` and `release-sdist` artifacts. See AGENTS.md.

## Performance & Regression Verification

Changes to search algorithms, deck evaluation, or other hot paths must
be validated with the local harness in `tools/bench/` (see its README):

- `regress.py run/compare` — fixed-seed regression. Deterministic
  scenarios must stay bit-identical; time-budgeted scenarios (DFS_GA /
  SA) are compared on top values only.
- `rl_quality.py` — RL hit-rate protocol (`DECK_RL_SEED_CACHE_DISABLE=1`;
  repeated runs must keep hitting the GA-reference optimum). RL stage
  budgets are a quality floor; never trim them for speed.
- `bench_matrix.py` — old-vs-new latency matrix; build the old version
  from a git worktree and run both builds in the same session.

Fixtures (masterdata, music metas, user suite) are local-only and must
never be committed.

Every bound in `src/deck-recommend/find-best-cards-xbb.cpp` has to hold for
every request shape, or XBB silently drops better decks. The shapes that have
gone wrong are a fixed leader in solo or auto live, a repeated index in
`specific_skill_order`, and a teammate score-up with a specific order. After
changing a bound, check that a short `limit` returns the head of the list from
a `limit` above the number of decks, as `XbbSkillSlotBoundTests` does. See
"High-Risk Areas" in AGENTS.md.

`src/live-score/chart-parser.*` and `chart-scorer.*` reproduce the game client bit for
bit: keep the `f32::` helpers and the order of operations, and compare the whole local
chart library with the reference implementation after a change.

## Safety Checks (sanitizers, fuzzing, hardening)

Commands and details are in `tools/bench/README.md` (加固、消毒器与 fuzz):

- Native builds are hardened by default (`SEKAI_HARDENING`: stack protector,
  zero-initialized locals); standard-library assertions cost ~4-10% on hot
  paths and are opt-in (`-DSEKAI_HARDENING_STDLIB=ON`).
- `-DSEKAI_SANITIZE=address,undefined|thread -DSEKAI_BUILD_DRIVERS=ON` builds
  sanitized modules plus `tools/sanitize/engine_stress`; run Python against
  them through `tools/sanitize/run_python.sh` (preloads the runtime).
- `-DSEKAI_FUZZ=ON` (clang with libFuzzer) builds the `fuzz/` harnesses;
  `tools/sanitize/run_fuzzers.sh` runs them. Seeds and base data in `fuzz/`
  are synthetic (`fuzz/make_seeds.py`); never put real fixtures there.
- Known, still-open UB is listed in `tools/sanitize/ubsan.supp`; remove the
  entry in the change that fixes it. clang-tidy (`.clang-tidy`) is
  informational and compared against `tools/sanitize/clang_tidy_baseline.txt`.

## Git Commits

All commit subjects must follow:

```text
[Type] Short description starting with capital letter
```

Allowed types: `[Feat]`, `[Fix]`, `[Chore]`, `[Docs]`.

Rules:

- Description starts with a capital letter.
- Use imperative mood: `Add ...`, not `Added ...`.
- No trailing period.
- Keep the subject at or below roughly 70 characters.
- Agent attribution uses a standard `Co-authored-by:` trailer in the commit
  body, separated from the subject by a blank line.
- Before creating any commit, ask the user whether this commit should publish a
  new version.
- If the user wants a new version, bump the relevant package versions according
  to the user's requested release level. Versions must use `major.minor.patch`
  format.
- If the user does not want a new version, create the commit without changing
  package versions.

Project examples:

```text
[Feat] Add MySekai bonus target support
[Fix] Parse compact runtime user cards
[Chore] Update pybind11 build metadata
[Docs] Document deck recommend options
```

Agent-authored commit example:

```text
[Docs] Add agent commit guidelines

Co-authored-by: Codex <noreply@openai.com>
```
