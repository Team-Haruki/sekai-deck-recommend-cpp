# AGENTS.md

This file applies to the entire `sekai-deck-recommend-cpp` repository and is
the single source of truth for it. `CLAUDE.md` imports this file and
`.github/copilot-instructions.md` points to it.

## Project Overview

`sekai-deck-recommend-cpp` is Team Haruki's maintained fork of the C++ Project
Sekai deck recommendation and calculation engine. The previous C++ optimization
project is [NeuraXmy/sekai-deck-recommend-cpp](https://github.com/NeuraXmy/sekai-deck-recommend-cpp).
Some modifications are based on
[moe-sekai/sekai-deck-recommend-cpp](https://github.com/moe-sekai/sekai-deck-recommend-cpp).
This fork ships Python bindings and a WebAssembly/npm package target. It is
used directly by Python callers, by browser/Worker callers through wasm, and by
Team Haruki's `deck-service` through a C/Rust FFI bridge.

This is production scoring code. Changes to card power, deck selection, event
bonus, support deck, live score, userdata parsing, or masterdata loading can
change live automation behavior downstream.

## Repository Layout

- `src/`: core C++ engine sources.
- `src/deck-recommend/`: event, challenge live, MySekai, and base deck
  recommendation logic; result ordering for emitted detail fields.
- `src/deck-information/`: fixed deck lookup and deck power aggregation.
- `src/card-information/`: card detail, power, skill, and image state logic.
- `src/live-score/`: live score, skill ordering, multi-live active bonus,
  and fixed-live timing calculations; the SUS chart parser (`chart-parser.*`) and
  chart-based scoring with micro-timing (`chart-scorer.*`).
- `src/event-point/`: event point and event bonus calculations.
- `src/data-provider/`: static data, masterdata, music metas, and userdata
  loading.
- `src/user-data/`: user-data model parsers. Production API payloads are
  object/dictionary shaped. Compact arrays can appear in Mongo-exported local
  fixtures, but they are not the runtime API contract.
- `src/master-data/`: masterdata model structs.
- `3rdparty/yyjson/`: vendored yyjson dependency for masterdata, music metas,
  userdata parsing, and wasm JSON-in / JSON-out binding payloads.
- `3rdparty/pybind11/`: pybind11 submodule for the Python binding. It is pinned to
  a development commit, not a release (see "pybind11 pin" under Packaging And
  Release).
- `src/sekai_deck_recommend.cpp` and `src/sekai_deck_recommend.pyi`: Python
  binding surface; `src/sekai_deck_recommend_wasm.cpp`: wasm binding (see
  Bindings below).
- `npm/haruki-sekai-deck-recommend-cpp/`: npm package scaffold for the wasm
  build.
- `tests/`: Python `unittest` suites (binding smoke/area-item tests and the
  bench tooling tests).
- `tools/bench/`: local benchmark and regression harness.
- `scripts/ci/`: CI helper scripts (`build-npm.sh`, `coverage.sh`).
- `data/`: static data required by the engine. `data/rl_seed_cache.tsv` is a
  runtime-generated RL warm-start cache (written when `DECK_DATA_DIR` or
  `DECK_RL_SEED_CACHE_FILE` is set). Only the default
  `data/rl_seed_cache.tsv` path is gitignored; add any custom in-repository
  cache path to `.gitignore`, and never commit generated cache files.

## Build And Test

Prerequisites: CMake ≥ 3.15, C++20 compiler (GCC/Clang/MSVC), Python 3.10+
with development headers.

Common local checks:

```bash
uv pip install -e . -v
uv run python -c "import sekai_deck_recommend_cpp"
```

`pip install -e . -v` remains supported for callers that are not using uv.

When this repository is being changed for `deck-service`, also validate from
that sibling repository:

```bash
cd ../deck-service
cargo check
cargo build
```

Python tests (the same suites `scripts/ci/coverage.sh` runs in CI, without the
coverage instrumentation). The binding tests import the bare native module from
`SEKAI_BINDING_DIR`:

```bash
cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native -j
SEKAI_BINDING_DIR="$PWD/build/native" python -m unittest discover -s tests -p 'test_binding*.py'
python -m unittest discover -s tests -p 'test_bench_tools.py'
```

If submodules are missing after cloning:

```bash
git submodule update --init --recursive
```

### WebAssembly build

Browser/Worker target (Embind binding via `src/sekai_deck_recommend_wasm.cpp`).
Requires `emsdk` activated in the shell:

```bash
mkdir build_wasm && cd build_wasm
emcmake cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j
```

Outputs ES6 module glue (`sekai_deck_recommend.js`) + `sekai_deck_recommend.wasm`.
The CMakeLists branches on `EMSCRIPTEN`: the pybind11 binding is dropped and the
Embind binding is linked instead. Static files in `data/` are embedded into the
wasm via `--embed-file`; runtime masterdata/music-metas are pushed in by the JS
caller.

The npm package scaffold lives in `npm/haruki-sekai-deck-recommend-cpp` and is
reserved as `haruki-sekai-deck-recommend-cpp`. It should contain only the wasm
loader, `.wasm` binary, wrapper helpers, and TypeScript declarations. Do not
bundle masterdata, music metas, or user data in the npm package; the application
provides them at runtime.

Local benchmark fixtures default to (see `tools/bench/common.py`; override with
`SEKAI_BENCH_MASTERDATA`, `SEKAI_BENCH_MUSICMETAS`, `SEKAI_BENCH_USERDATA`):

- masterdata: `./haruki-sekai-master/master` (inside the repo, gitignored)
- music metas: `../music_metas.json` (beside the repo)
- user data: `./collections.suite.json` (inside the repo, gitignored)

These fixtures are not package assets and should not be committed from this
repository.

## Packaging And Release

- PyPI package name: `haruki-sekai-deck-recommend-cpp`.
- npm package name: `haruki-sekai-deck-recommend-cpp`.
- The workflows reuse the shared templates in
  [`seiunx-dev/ci-templates`](https://github.com/seiunx-dev/ci-templates) at `@v1`
  where one fits (release gate, GitHub Release, Sonar, actionlint). cibuildwheel
  (scikit-build-core + pybind11) and the emsdk build have no template, so those jobs
  stay in the thin callers with a comment saying why. Reuse the templates first;
  customize only when they genuinely cannot meet a need, and fix template bugs
  upstream (new `v1.x.y` tag) instead of working around them here.
- `ci.yml` (`CI`, `master` pushes, PRs to `master`, manual dispatch): wheels per
  OS (linux x64 manylinux, Windows x64 with clang-cl + Ninja, macOS arm64) for
  cp312 (builds the abi3 wheel), cp314 (installs and tests that same wheel) and
  cp314t (version-specific build), each running `scripts/ci/test_wheel.py`, the
  WebAssembly build + `npm pack` (`scripts/ci/build-npm.sh`, emsdk
  pinned), the coverage build (`scripts/ci/coverage.sh`: instrumented native
  module, unittest, gcovr) feeding `Sonar`, ASan+UBSan and TSan runs
  (`sanitizers`), 60 s libFuzzer smoke per harness (`fuzz`), a non-blocking
  `clang-tidy` report, and actionlint. The aggregate job **`CI OK`** (which
  includes `sanitizers` and `fuzz`) is the only required status check.
- `release.yml` (`Release`): bump `version` in `pyproject.toml` and
  `npm/haruki-sekai-deck-recommend-cpp/package.json` in a PR → merge and wait for
  `CI OK` on `master` → push the tag `v<version>`. `release-gate` refuses a tag that
  differs from either file and waits for `CI OK` on the tagged commit. The run builds
  five wheels per platform (linux x64/arm64 manylinux and musllinux, Windows x64,
  macOS arm64; one job each; musllinux legs may fail without blocking the release, as
  before), the sdist and the npm wasm package. See "Wheel set" below.
  Only after every build is done does it create the GitHub Release (all artifacts +
  `SHA256SUMS-<tag>.txt`) and publish to PyPI and npm. Manual dispatch is a dry run
  that builds everything and publishes nothing.
- PyPI and npm publishing use Trusted Publishing/OIDC. Keep the GitHub
  environments named `pypi-publish` and `npm-publish` unless the publishing
  setup is intentionally redesigned. Both trusted publishers must name the
  workflow file `release.yml`.
- The GitHub Release carries both PyPI artifacts and the npm tarball; PyPI
  publishing downloads only the `release-wheels-*` and `release-sdist` artifacts.

### Wheel set

A release has 30 wheels, five per platform:

| Wheel tag | Serves | Built by |
|-----------|--------|----------|
| `cp310-cp310`, `cp311-cp311` | CPython 3.10 and 3.11 | their own interpreter |
| `cp312-abi3` | CPython 3.12 and every later version with the GIL | cp312 |
| `cp314-cp314t`, `cp315-cp315t` | free-threaded CPython 3.14 and 3.15 | their own interpreter |

- `wheel.py-api = "cp312"` in `pyproject.toml` selects the abi3 tag. scikit-build-core
  applies it only on CPython 3.12+ with the GIL and then sets `SKBUILD_SABI_COMPONENT`,
  which `CMakeLists.txt` turns into pybind11's `STABLE_ABI` build. Other interpreters
  and plain `cmake` builds produce the version-specific module as before
  (`-DSEKAI_STABLE_ABI=ON` forces the stable-ABI build for a local check).
- Build the abi3 wheel with CPython 3.12, the version it targets. CMake on CPython
  3.15+ names the module `.abi3-<platform>.so`, which 3.12–3.14 do not load.
- cp313, cp314 and cp315 stay in the release's interpreter list although they build
  nothing: cibuildwheel installs the abi3 wheel on each of them and runs
  `scripts/ci/test_wheel.py`, which checks the wheel tag and runs the binding tests.
  A new CPython version needs no new wheel; add it to that list so it is tested.
- pybind11's stable ABI starts at CPython 3.12, so 3.10 and 3.11 keep their own
  wheels until support for them is dropped. Free-threaded CPython has no `abi3`;
  its stable ABI (`abi3t`) starts at 3.15 and is not used here yet.
- The stable ABI does not affect the wasm package or callers that compile `src/`
  directly, such as deck-service.

### pybind11 pin

`3rdparty/pybind11` is pinned to the development commit `d817898e` (2026-12-17,
version `3.2.0a0`). Stable-ABI support was merged into pybind11's `master` on
2026-11-12 ([pybind/pybind11#6198](https://github.com/pybind/pybind11/pull/6198)) and
is not in a release yet: the newest release, `v3.1.0`, does not compile under
`Py_LIMITED_API`. The binding code needed no change, and the same abi3 module passed
the binding tests on CPython 3.12, 3.13 and 3.14.

Whenever you update a dependency, touch the packaging, or prepare a release, check
whether pybind11 has published a release with stable-ABI support, and move the
submodule to it in the same change if so:

```bash
gh release list -R pybind/pybind11 -L 5
# A release newer than v3.1.0 whose changelog lists the stable ABI (abi3) qualifies.
git -C 3rdparty/pybind11 fetch --tags origin
git -C 3rdparty/pybind11 checkout <tag>
git add 3rdparty/pybind11
```

Then rebuild, run the binding tests, let CI build and test the wheels, and replace
this section with a one-line note of the release in use. Until then, do not move the
pin to another development commit without a reason (a fix this project needs), and
rerun the same checks if you do.

### Release notes

Release notes are written in English and follow the org standard
[RELEASE_NOTES.md](https://github.com/seiunx-dev/ci-templates/blob/main/RELEASE_NOTES.md).

- Title every release with the tag only, for example `v0.4.2`.
- Publish a tag as a pre-release only when it has an `-alpha`, `-beta` or `-rc`
  suffix; every other tag is a regular release, and every tag gets a release.
- Omit empty sections, and end each item with its PR number `(#123)` (the short
  commit SHA when there is no PR).
- After the `Release` workflow publishes the GitHub Release, rewrite its
  auto-generated notes to the standard with
  `gh release edit <tag> --notes-file <file>`.

## Engineering Rules

- C++20. Headers and implementations live next to each other in `src/<area>/`.
- Masterdata, music metas, userdata parsing, and the wasm binding's JSON-in /
  JSON-out payloads go through yyjson via `src/common/collection-utils.h`.
- Prefer small, behavior-focused changes over broad refactors.
- Do not rewrite scoring, event bonus, support deck, or skill order logic unless
  the task explicitly requires it.
- Prefer clear validation errors for malformed options and missing userdata.
- Preserve existing enum mapping and validation behavior unless a caller-visible
  migration is intentional.
- Treat production userdata as object/dictionary shaped. Do not add runtime API
  behavior for Mongo-exported compact arrays unless the task is specifically
  about local fixtures or migration tooling.
- Be careful with `std::optional` fields in score details; missing bonus data
  should not silently become a different calculation.
- Do not change static data or generated assets unless the task explicitly
  needs it.
- For code used through deck-service, remember that C++ exceptions cross the
  boundary as error strings; write messages that help identify the bad input.
- Use concise comments only when the calculation or data shape is not obvious.

## Bindings

Two parallel binding files live next to the engine:

- `src/sekai_deck_recommend.cpp` — pybind11 binding for the Python wheel.
- `src/sekai_deck_recommend_wasm.cpp` — Embind binding for the WebAssembly
  build. JSON-in / JSON-out surface (`recommend(optionsJson)` returns a JSON
  string).

`deck-service` compiles neither of these: it builds only the engine sources and
ships its own C bridge (`cpp_bridge/deck_recommend_c.cpp` in that repository),
which parses the options itself.

Option validation logic is therefore duplicated in three places until a shared
core is extracted; when adding a field to `DeckRecommendOptions`, update both
binding files here, keep their schemas identical, and make the matching change
in the deck-service bridge.

## High-Risk Areas

These spots have produced production-visible regressions in the past — read
the surrounding code before changing them, and prefer adding tests or running
the deck-service integration build:

- `src/live-score/live-calculator.cpp`: skill ordering, multi-live active bonus,
  and fixed live score timing.
- `src/deck-recommend/base-deck-recommend.{h,cpp}`: card filtering and the
  shared deck recommendation config used by every recommender.
- `src/deck-recommend/deck-result-update.*`: result ordering and emitted detail
  fields consumed by deck-service.
- `src/data-provider/user-data.cpp` and `src/user-data/*`: downstream runtime
  userdata compatibility.
- `src/card-information/*`: power breakdowns and card state normalization.
- `src/live-score/chart-parser.*` and `chart-scorer.*`: they reproduce the game client
  bit for bit (binary32 at every step, stable ordering, CRLF-dependent speed changes), and
  the scores were checked against real plays. Keep the `f32::` helpers and the order of
  operations. After a change, compare notes and scores with the reference implementation
  on the whole local chart library; the synthetic chart in `tests/test_binding_chart.py`
  is too small to catch a rounding difference.
- `src/deck-recommend/recommend-chart-score.cpp`: re-ranks `limit + 50` searched decks by
  the replayed score. The search itself must use the same coefficients (`applyTo`).
- `src/deck-recommend/find-best-cards-xbb.cpp`: every bound has to hold for
  every request shape, or XBB silently drops better decks. The shapes that have
  gone wrong are a fixed leader in solo or auto live (another member can out-skill
  the leader), a repeated index in `specific_skill_order`, and a teammate score-up
  with a specific order. After changing a bound, check that a short `limit`
  returns the head of the list from a `limit` above the number of decks, as
  `XbbSkillSlotBoundTests` does: with no threshold nothing is pruned, so the
  long list does not depend on the bounds.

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

Allowed types:

| Type      | Usage                                                 |
|-----------|-------------------------------------------------------|
| `[Feat]`  | New feature or capability                             |
| `[Fix]`   | Bug fix                                               |
| `[Chore]` | Maintenance, refactoring, dependency or build changes |
| `[Docs]`  | Documentation-only changes                            |

Rules:

- Description starts with a capital letter.
- Use imperative mood: `Add ...`, not `Added ...`.
- No trailing period.
- Keep the subject at or below roughly 70 characters.
- Agent attribution uses the standard Git `Co-authored-by:` trailer in the
  commit body, not a free-form `Agent:` line. This makes GitHub render the
  co-author avatar on the commit page.
- The trailer must be on its own line, separated from the subject by a blank
  line, in the form `Co-authored-by: <Display Name> <email>`.
- Before creating any commit, ask the user whether this commit should publish a
  new version.
- If the user wants a new version, bump the relevant package versions according
  to the user's requested release level. For this repository that normally means
  `pyproject.toml` and, when npm is affected, `npm/haruki-sekai-deck-recommend-cpp/package.json`.
- Version values for release bumps must use `major.minor.patch` format.
- If the user does not want a new version, create the commit without changing
  package versions.

Suggested values per agent:

- Claude: `Co-authored-by: Claude <Model> <noreply@anthropic.com>` with the
  actual model name (e.g. `Claude Fable 5`, `Claude Opus 4.7`,
  `Claude Haiku 4.5`)
- Codex: `Co-authored-by: Codex <noreply@openai.com>`
- Copilot: `Co-authored-by: Copilot <223556219+Copilot@users.noreply.github.com>`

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
