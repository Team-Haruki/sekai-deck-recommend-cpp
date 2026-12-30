export type SekaiRegion = "jp" | "tw" | "en" | "kr" | "cn"

export type RecommendTarget = "score" | "skill" | "power" | "bonus"

export type RecommendAlgorithm = "sa" | "dfs" | "ga" | "dfs_ga" | "rl" | "xbb"

export type MusicDifficulty = "easy" | "normal" | "hard" | "expert" | "master" | "append"

export type LiveType =
  | "multi"
  | "solo"
  | "challenge"
  | "cheerful"
  | "auto"
  | "mysekai"
  | "challenge_auto"

export type EventAttr = "mysterious" | "cool" | "pure" | "cute" | "happy"

export type UnitType = "light_sound" | "idol" | "street" | "theme_park" | "school_refusal" | "piapro"

export type EventType = "marathon" | "cheerful_carnival" | "world_bloom"

export type SkillChooseStrategy = "average" | "max" | "min"
export type MultiUnitBonusEvaluation = "by_deck" | "force_on" | "force_off"

export type SkillOrderChooseStrategy = SkillChooseStrategy | "specific"

export interface WasmModuleOptions {
  locateFile?: (path: string, prefix: string) => string
  print?: (text: string) => void
  printErr?: (text: string) => void
  [key: string]: unknown
}

export interface CreateSekaiDeckRecommendOptions {
  wasmUrl?: string
  staticDataPath?: string
  locateFile?: (path: string, prefix: string) => string
  moduleOptions?: WasmModuleOptions
}

export interface CardConfig {
  disable?: boolean
  level_max?: boolean
  episode_read?: boolean
  master_max?: boolean
  skill_max?: boolean
  canvas?: boolean
  level?: number
  skill_level?: number
  master_rank?: number
  episode_read_count?: number
}

export interface SingleCardConfig extends CardConfig {
  card_id: number
}

export interface SaOptions {
  run_num?: number
  seed?: number
  max_iter?: number
  max_no_improve_iter?: number
  time_limit_ms?: number
  start_temprature?: number
  cooling_rate?: number
  debug?: boolean
}

export interface GaOptions {
  seed?: number
  debug?: boolean
  max_iter?: number
  max_no_improve_iter?: number
  /** Integer in [1, 1000000]; default 10000. */
  pop_size?: number
  /** Integer in [1, pop_size]; default 1000. */
  parent_size?: number
  elite_size?: number
  crossover_rate?: number
  base_mutation_rate?: number
  no_improve_iter_to_mutation_rate?: number
}

/**
 * Micro-timing: notes just outside a skill window are deliberately hit early or late so that
 * they are settled inside it, still Perfect. A failed attempt counts as no gain. Needs
 * music_chart; ignored for auto live. Multi live is supported for the room owner, whose skill
 * windows (teammates' skills included) open on time; those of the other players open later.
 */
export interface MicroOptions {
  /** Add the expected gain to the scores; default false. */
  enabled?: boolean
  /** Actual frame rate of the game in [20, 1000]; default 120. */
  fps?: number
  /** Random spread (standard deviation) of the hits in [0, 1000]; default 13. */
  hit_sigma_ms?: number
  /** Systematic error left after aiming in [-1000, 1000], negative is early; default 0. */
  hit_bias_ms?: number
  /** Success rate of every micro point in [0, 1]; overrides the three options above. */
  success_rate?: number
}

export interface RecommendOptions {
  region: SekaiRegion
  live_type: LiveType
  music_id: number
  music_diff: MusicDifficulty
  user_data?: unknown
  userData?: unknown
  user_data_str?: string
  userDataStr?: string
  user_data_file_path?: string
  userDataFilePath?: string
  event_id?: number
  world_bloom_event_turn?: number
  world_bloom_finale_turn?: number
  world_bloom_character_id?: number
  challenge_live_character_id?: number
  /** Memory-event simulation: all attributes +25%, native unit characters +75% total. */
  event_me_unit?: UnitType
  event_attr?: EventAttr
  event_unit?: UnitType
  event_type?: EventType
  target?: RecommendTarget
  algorithm?: RecommendAlgorithm
  /** Integers in [0, 100000]. */
  target_bonus_list?: number[]
  custom_bonus_attr?: EventAttr
  custom_bonus_character_ids?: number[]
  custom_bonus_character_support_units?: Record<string, Exclude<UnitType, "piapro">>
  filter_other_unit?: boolean
  /** Integer in [1, 10000]; default 10. */
  limit?: number
  member?: number
  fixed_cards?: number[]
  fixed_characters?: number[]
  forcedLeaderCharacterId?: number
  skill_reference_choose_strategy?: SkillChooseStrategy
  keep_after_training_state?: boolean
  /** How area item "multi_unit" effects (JP 7.0.0+) apply; default "by_deck". No effect without multi_unit rows. */
  multi_unit_bonus_evaluation?: MultiUnitBonusEvaluation
  multi_live_teammate_score_up?: number
  multi_live_teammate_power?: number
  best_skill_as_leader?: boolean
  multi_live_score_up_lower_bound?: number
  skill_order_choose_strategy?: SkillOrderChooseStrategy
  specific_skill_order?: number[]
  /**
   * Content of the official SUS chart of music_id and music_diff. Scores are then computed from
   * the chart instead of the music metas; see chart_error of the result if it cannot be used.
   */
  music_chart?: string
  micro_options?: MicroOptions
  timeout_ms?: number
  rarity_1_config?: CardConfig
  rarity_2_config?: CardConfig
  rarity_3_config?: CardConfig
  rarity_birthday_config?: CardConfig
  rarity_4_config?: CardConfig
  single_card_configs?: SingleCardConfig[]
  support_master_max?: boolean
  support_skill_max?: boolean
  sa_options?: SaOptions
  ga_options?: GaOptions
  [key: string]: unknown
}

export interface WorldBloomSupportOptions {
  region: SekaiRegion
  user_data?: unknown
  userData?: unknown
  user_data_str?: string
  userDataStr?: string
  user_data_file_path?: string
  userDataFilePath?: string
  event_id?: number
  world_bloom_event_turn?: number
  world_bloom_finale_turn?: number
  world_bloom_character_id?: number
  forcedLeaderCharacterId?: number
  event_unit?: UnitType
  support_master_max?: boolean
  support_skill_max?: boolean
  [key: string]: unknown
}

export interface AreaItemRecommendOptions {
  region: SekaiRegion
  card_ids: number[]
  user_data?: unknown
  userData?: unknown
  user_data_str?: string
  userDataStr?: string
  user_data_file_path?: string
  userDataFilePath?: string
  multi_unit_bonus_evaluation?: MultiUnitBonusEvaluation
  [key: string]: unknown
}

export interface RecommendAreaItem {
  area_id: number
  area_type: string
  area_view_type: string
  area_item_id: number
  next_level: number
  shop_item_id: number
  cost: {
    coin: number
    seed: number
    szk: number
  }
  power: number
  power_per_coin: number
}

export interface MusicRecommendOptions {
  region: SekaiRegion
  live_type: Exclude<LiveType, "mysekai">
  event_id?: number
  event_type?: EventType
  skill_order_choose_strategy?: SkillOrderChooseStrategy
  specific_skill_order?: number[]
  multi_live_teammate_score_up?: number
  multi_live_teammate_power?: number
  [key: string]: unknown
}

export interface RecommendMusic {
  music_id: number
  difficulty: MusicDifficulty
  live_score: number
  event_point: number | null
}

export interface MusicScoreNoteBase {
  time: number
}

export interface MusicScoreNote extends MusicScoreNoteBase {
  /** An ingameNotes master data id. */
  type: number
  longId?: number
}

/** Times are in seconds. */
export interface MusicScore {
  /** In play order. */
  notes: MusicScoreNote[]
  skills: MusicScoreNoteBase[]
  /** The latest one is the Fever start. */
  fevers?: MusicScoreNoteBase[]
}

/** Every live type is scored as an all-PERFECT play, including "auto" and "challenge_auto". */
export interface ExactLiveOptions {
  region: SekaiRegion
  /** "multi" and "cheerful" add Fever and Praise. */
  live_type: Exclude<LiveType, "mysekai">
  /** Integer in [1, 10000000]. */
  power: number
  /**
   * Score-up percentage of each skill event in chart order (100 = +100%). A skill is active in
   * [start, start + 5) seconds, checked 8 ms after a note's time because the game settles a note
   * on the next frame. Overlapping skills add up. In multi live each entry is the aggregate rate
   * of one activation: the leader's rate plus 20% of each other member's.
   */
  skills: number[]
  music_score: MusicScore | string
  /** Total power of the room, used for Praise. Defaults to power * 5. */
  multi_sum_power?: number
  /** Chart that sets the Fever window instead of music_score. */
  fever_music_score?: MusicScore | string
  /**
   * Play level of the chart, an integer in [1, 100]. The base score is multiplied by
   * 1 + (play_level - 5) * 0.005; if omitted that factor stays 1, which is lower than the
   * game's score for a chart above level 5.
   */
  play_level?: number
}

export interface ExactLiveNoteDetail {
  note_coefficient: number
  combo_coefficient: number
  judge_coefficient: number
  /**
   * The active skill percentages, then 50 while Fever is active. Skills add up; Fever multiplies
   * the finished note score by 1.5.
   */
  effect_bonuses: number[]
  score: number
}

export interface ExactLiveResult {
  /** Rounded down note scores plus active_bonus. */
  total: number
  /** Five Praises of floor(0.015 * room power) each; 0 outside multi live. */
  active_bonus: number
  notes: ExactLiveNoteDetail[]
}

export interface RecommendCard {
  card_id: number
  total_power: number
  base_power: number
  event_bonus_rate: number
  master_rank: number
  level: number
  skill_level: number
  skill_score_up: number
  skill_life_recovery: number
  episode1_read: boolean
  episode2_read: boolean
  after_training: boolean
  default_image: string
  has_canvas_bonus: boolean
}

/** Live score computed from the chart: exact for solo and challenge live, an estimate for multi and auto live. */
export interface ChartScore {
  /** Every note Perfect, no micro-timing, for the requested skill order strategy. */
  score: number
  /** Worst and best skill order; same as score for a specific order. */
  score_min: number
  score_max: number
  /** Including the expected micro-timing gain; null when micro-timing is off. */
  micro_score: number | null
  /** If every micro point succeeds; null when micro-timing is off. */
  micro_score_max: number | null
}

/** A note that can be moved into a skill window. Times in ms are relative to the note, negative is early. */
export interface MicroPoint {
  /** Chart time of the note in seconds. */
  time: number
  note_type:
    | "normal"
    | "long"
    | "long_end"
    | "flick"
    | "long_end_flick"
    | "friction"
    | "friction_long"
    | "friction_long_end"
    | "friction_flick"
  critical: boolean
  /** Skill activation (0-5) whose window the note is moved into. */
  skill_index: number
  aim_ms: number
  earliest_ms: number
  /** Exclusive. */
  latest_ms: number
  success_rate: number
  /** Score gained on success = skill_score * total power * 4 * skill score up / 100. */
  skill_score: number
}

export interface RecommendDeck {
  score: number
  live_score: number
  mysekai_event_point: number
  total_power: number
  base_power: number
  area_item_bonus_power: number
  character_bonus_power: number
  honor_bonus_power: number
  fixture_bonus_power: number
  gate_bonus_power: number
  event_bonus_rate: number
  support_deck_bonus_rate: number
  multi_live_score_up: number
  /** null without a usable music_chart; otherwise score and live_score are based on it. */
  chart_score: ChartScore | null
  support_deck_cards?: WorldBloomSupportCard[]
  cards: RecommendCard[]
}

export interface RecommendResult {
  decks: RecommendDeck[]
  /** Wall-clock time of the search algorithm itself in milliseconds (excludes option/user-data parsing and result serialization). */
  cost_ms: number
  score_source: "music_metas" | "chart"
  /** Why the given music_chart could not be used. */
  chart_error: string | null
  /** Kind of chart_error; music_not_found means the master data does not have this music difficulty. */
  chart_error_code: "parse_failed" | "music_not_found" | "note_count_mismatch" | null
  /** Micro points of the chart when micro-timing is enabled. */
  micro_points: MicroPoint[]
}

/** Immutable, reusable user-data snapshot bound to one engine, region, and master-data generation. */
export class SekaiDeckRecommendUserData {
  private constructor()
  readonly disposed: boolean
  dispose(): void
}

export interface WorldBloomSupportCard {
  card_id: number
  bonus: number
  skill_level?: number
  master_rank?: number
  level?: number
  after_training?: boolean
  default_image?: string
}

/**
 * Input limits (shared with the Python binding): option fields must have their declared JSON
 * types (integers must be integers, booleans must be booleans) or the call throws an Error;
 * user data is limited to 256 MiB, each master data value to 512 MiB, music metas to 256 MiB,
 * a music score to 64 MiB and an options JSON string to 512 MiB. A failed load/update keeps
 * the previously loaded data for that region.
 */
export interface RawSekaiDeckRecommendInstance {
  updateMasterdataFromObject(data: Record<string, unknown>, region: SekaiRegion): void
  updateMusicmetasFromString(data: string, region: SekaiRegion): void
  createUserData(dataJson: string, region: SekaiRegion): RawSekaiDeckRecommendUserData
  recommend(optionsJson: string): string
  recommendWithUserData(optionsJson: string, userData: RawSekaiDeckRecommendUserData): string
  recommendBatch(optionsJsonArray: string): string
  recommendBatchWithUserData(optionsJsonArray: string, userData: RawSekaiDeckRecommendUserData): string
  recommendAreaItems(optionsJson: string): string
  recommendMusic(optionsJson: string): string
  calculateExactLive(optionsJson: string): string
  getWorldBloomSupportCards(optionsJson: string): string
  delete(): void
}

export interface RawSekaiDeckRecommendUserData {
  delete(): void
}

export interface RawSekaiDeckRecommendModule {
  SekaiDeckRecommend: new () => RawSekaiDeckRecommendInstance
  initDataPath(path: string): void
  /** Effective only in wasm builds compiled with SEKAI_WASM_THREADS; a no-op in the default single-threaded package. */
  setEngineThreadCount(count: number): void
  [key: string]: unknown
}

export function createSekaiDeckRecommendModule(
  moduleOptions?: WasmModuleOptions,
): Promise<RawSekaiDeckRecommendModule>

export class SekaiDeckRecommendWasm {
  constructor(module: RawSekaiDeckRecommendModule)
  readonly module: RawSekaiDeckRecommendModule
  loadMasterData(region: SekaiRegion, data: Record<string, unknown>): void
  loadMusicMetas(region: SekaiRegion, data: string | object): void
  /** Parses a user-data snapshot once for reuse. Must be called after loadMasterData for the region. */
  createUserData(region: SekaiRegion, data: string | Record<string, unknown>): SekaiDeckRecommendUserData
  recommend(options: RecommendOptions, userData?: SekaiDeckRecommendUserData): RecommendResult
  /** Runs each request through the full recommend pipeline; results are returned in input order. */
  recommendBatch(optionsList: RecommendOptions[], userData?: SekaiDeckRecommendUserData): RecommendResult[]
  getWorldBloomSupportCards(options: WorldBloomSupportOptions): WorldBloomSupportCard[]
  recommendAreaItems(options: AreaItemRecommendOptions): RecommendAreaItem[]
  recommendMusic(options: MusicRecommendOptions, deck: RecommendDeck): RecommendMusic[]
  calculateExactLive(options: ExactLiveOptions): ExactLiveResult
  dispose(): void
}

export function createSekaiDeckRecommend(
  options?: CreateSekaiDeckRecommendOptions,
): Promise<SekaiDeckRecommendWasm>

export default createSekaiDeckRecommend
