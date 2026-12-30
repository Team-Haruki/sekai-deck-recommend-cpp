# haruki-sekai-deck-recommend-cpp

WebAssembly package for Haruki Sekai Deck Recommendation C++.

This package contains only the WebAssembly engine and a small JavaScript wrapper.
It does not include Project Sekai master data, music metas, or user data.
Applications should load those datasets from their own API, CDN, cache, or local
files.

## Build

From the repository root, with `emsdk` activated:

```bash
emcmake cmake -S . -B build_wasm -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_wasm -j
cd npm/haruki-sekai-deck-recommend-cpp
npm pack
```

`prepack` copies `build_wasm/sekai_deck_recommend.js` and
`build_wasm/sekai_deck_recommend.wasm` into this package.

## Usage

```ts
import { createSekaiDeckRecommend } from "haruki-sekai-deck-recommend-cpp"
import wasmUrl from "haruki-sekai-deck-recommend-cpp/sekai_deck_recommend.wasm?url"

const engine = await createSekaiDeckRecommend({ wasmUrl })

engine.loadMasterData("jp", masterData)
engine.loadMusicMetas("jp", musicMetasText)

const userData = engine.createUserData("jp", suiteData)
const result = engine.recommend({
  region: "jp",
  live_type: "multi",
  event_id: 205,
  world_bloom_character_id: 5,
  target: "score",
  algorithm: "ga",
  music_id: 1,
  music_diff: "easy",
  single_card_configs: [{
    card_id: 12345,
    level: 60,
    skill_level: 4,
    master_rank: 5,
    episode_read_count: 2,
    canvas: true,
  }],
  limit: 10,
  timeout_ms: 15000,
}, userData)

userData.dispose()
engine.dispose()
```

For repeated recommendations, `createUserData` parses an immutable user-data
snapshot once and the optional second argument reuses it in both `recommend`
and `recommendBatch`. Passing `user_data` inline remains supported. Recreate
the snapshot after reloading master data for its region; disposing the engine
also disposes its remaining snapshots.

Pass the official SUS chart of the song to compute the scores from the chart instead
of the music metas, and optionally count the expected gain of micro-timing:

```ts
const result = engine.recommend({
  region: "jp",
  live_type: "solo",
  event_id: 205,
  music_id: 1,
  music_diff: "expert",
  music_chart: susText, // keep the file's line endings
  micro_options: { enabled: true, fps: 120 },
}, userData)

result.score_source // "chart", or "music_metas" with the reason in chart_error
result.decks[0].chart_score
result.micro_points
```

Solo and challenge live scores are replayed note by note with every note Perfect;
multi and auto live stay estimates. Micro-timing in multi live is calculated for the
room owner. `index.d.ts` describes every option and field.

`calculateExactLive` scores a parsed chart note by note as an all-PERFECT play:

```ts
const detail = engine.calculateExactLive({
  region: "jp",
  live_type: "solo",
  power: 300000,
  skills: [120, 100, 100, 100, 100, 120],
  music_score: musicScore,
  play_level: 30,
})
```

`skills` are score-up percentages, one per skill event in chart order
(100 = +100%); overlapping skills add up. In multi live each entry is the
aggregate rate of one activation: the leader's rate plus 20% of each other
member's. Pass the chart's `play_level`: without it the level factor
`1 + (play_level - 5) * 0.005` stays 1, which is lower than the game's score for
a chart above level 5.

Run recommendation calls in a Web Worker for production UI usage. Master data can
be tens of MiB after JSON encoding, and long-running algorithms should not block
the main thread.
