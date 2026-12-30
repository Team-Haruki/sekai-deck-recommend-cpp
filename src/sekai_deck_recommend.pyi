from typing import Optional, Dict, Any, List, Union


class DeckRecommendUserData:
    """
    User data for deck recommendation
    Methods:
        load_from_file(path: str) -> None: Load user data from a local file
        load_from_bytes(data: Union[str, bytes]) -> None: Load user data from string or bytes
    User data is limited to 256 MiB. A failed load keeps the previously loaded data.
    Passing a never-loaded instance as options.user_data raises ValueError.
    """
    
    def __init__(self) -> None:
        ...
    
    def load_from_file(self, path: str) -> None:
        ...
    
    def load_from_bytes(self, data: Union[str, bytes]) -> None:
        ...


class DeckRecommendCardConfig:
    """
    Card config for a specific rarity
    Attributes:
        disable (bool): Disable this rarity, default is False
        level_max (bool): Always use max level, default is False
        episode_read (bool): Always use read episode, default is False
        master_max (bool): Always use max master rank, default is False
        skill_max (bool): Always use max skill level, default is False
        canvas (bool): Always use canvas bonus, default is False
        level (int): Exact card level override, clamped by card rarity max level
        skill_level (int): Exact skill level override, clamped by card rarity max skill level
        master_rank (int): Exact master rank override in 0-5
        episode_read_count (int): Exact read episode count in 0-2
    """
    
    disable: Optional[bool]
    level_max: Optional[bool]
    episode_read: Optional[bool]
    master_max: Optional[bool]
    skill_max: Optional[bool]
    canvas: Optional[bool]
    level: Optional[int]
    skill_level: Optional[int]
    master_rank: Optional[int]
    episode_read_count: Optional[int]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendCardConfig':
        ...


class DeckRecommendSingleCardConfig:
    """
    Card config for single card
    Attributes:
        card_id (int): Card ID
        disable (bool): Disable this card, default is False
        level_max (bool): Always use max level, default is False
        episode_read (bool): Always use read episode, default is False
        master_max (bool): Always use max master rank, default is False
        skill_max (bool): Always use max skill level, default is False
        canvas (bool): Always use canvas bonus, default is False
        level (int): Exact card level override, clamped by card rarity max level
        skill_level (int): Exact skill level override, clamped by card rarity max skill level
        master_rank (int): Exact master rank override in 0-5
        episode_read_count (int): Exact read episode count in 0-2
    """
    
    card_id: int
    disable: Optional[bool]
    level_max: Optional[bool]
    episode_read: Optional[bool]
    master_max: Optional[bool]
    skill_max: Optional[bool]
    canvas: Optional[bool]
    level: Optional[int]
    skill_level: Optional[int]
    master_rank: Optional[int]
    episode_read_count: Optional[int]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendSingleCardConfig':
        ...


class DeckRecommendSaOptions:
    """
    Simulated annealing options
    Attributes:
        run_num (int): Number of simulated annealing runs, default is 20
        seed (int): Random seed, leave it None or use -1 for random seed, default is None
        max_iter (int): Maximum iterations, default is 1000000
        max_no_improve_iter (int): Maximum iterations without improvement, default is 10000
        time_limit_ms (int): Time limit of each run in milliseconds, default is 200
        start_temprature (float): Start temperature, default is 1e8
        cooling_rate (float): Cooling rate, default is 0.999
        debug (bool): Whether to print debug information, default is False
    """
    run_num: Optional[int]
    seed: Optional[int]
    max_iter: Optional[int]
    max_no_improve_iter: Optional[int]
    time_limit_ms: Optional[int]
    start_temprature: Optional[float]
    cooling_rate: Optional[float]
    debug: Optional[bool]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendSaOptions':
        ...


class DeckRecommendGaOptions:
    """
    Genetic algorithm options
    Attributes:
        seed (int): Random seed, leave it None or use -1 for random seed, default is None
        debug (bool): Whether to print debug information, default is False
        max_iter (int): Maximum iterations, default is 1000000
        max_no_improve_iter (int): Maximum iterations without improvement, default is 5
        pop_size (int): Population size in [1, 1000000], default is 10000
        parent_size (int): Parent size in [1, pop_size], default is 1000
        elite_size (int): Elite size, default is 0
        crossover_rate (float): Crossover rate, default is 1.0
        base_mutation_rate (float): Base mutation rate, default is 0.1
        no_improve_iter_to_mutation_rate (float): Rate of no improvement iterations to mutation rate (mutation_rate = base_mutation_rate + no_improve_iter * no_improve_iter_to_mutation_rate), default is 0.02
    """
    seed: Optional[int]
    debug: Optional[bool]
    max_iter: Optional[int]
    max_no_improve_iter: Optional[int]
    pop_size: Optional[int]
    parent_size: Optional[int]
    elite_size: Optional[int]
    crossover_rate: Optional[float]
    base_mutation_rate: Optional[float]
    no_improve_iter_to_mutation_rate: Optional[float]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendGaOptions':
        ...


class DeckRecommendMicroOptions:
    """
    Micro-timing options: some notes just outside a skill window are deliberately hit
    early or late so that they are settled inside it, while still being Perfect.
    A failed attempt is counted as no gain. Needs music_chart; ignored for auto live.
    Multi live is supported for the room owner, whose skill windows (teammates' skills
    included) open on time; those of the other players open later by the network delay.
    Attributes:
        enabled (bool): Whether to add the expected gain to the scores, default is False
        fps (float): Actual frame rate of the game in [20, 1000], default is 120
        hit_sigma_ms (float): Random spread (standard deviation) of the hits in [0, 1000], default is 13
        hit_bias_ms (float): Systematic error left after aiming in [-1000, 1000], negative is early, default is 0
        success_rate (float): Success rate of every micro point in [0, 1]. Overrides the
            three options above, default is None (estimated for each point)
    """
    enabled: Optional[bool]
    fps: Optional[float]
    hit_sigma_ms: Optional[float]
    hit_bias_ms: Optional[float]
    success_rate: Optional[float]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendMicroOptions':
        ...


class DeckRecommendOptions:
    """
    Deck recommend options
    Attributes:
        target (str): Target of the recommendation in ["score", "power", "skill", "bonus"], default is "score"
        algorithm (str): one of ["dfs", "ga", "dfs_ga", "rl", "sa", "xbb"].
            Default is "ga" ("dfs" for challenge live types).
            - "dfs": exact branch-and-bound search. For score target on marathon/banner
              events and challenge live it typically completes the full card pool within
              ~200ms and returns provably optimal decks; for world bloom / mysekai the
              bound is loose, so give it a timeout_ms budget.
            - "rl": lowest latency with learned warm starts; recommended for
              high-throughput services.
            - "dfs_ga": adaptive hybrid — exact DFS result when it completes in budget,
              GA refinement otherwise (world bloom / mysekai).
            - "xbb": exact branch-and-bound over attribute/unit contexts with an exact
              leaf evaluation. Returns the exact top-`limit` decks (ties at the last
              place may be broken differently) unless timeout_ms is hit, usually in a
              few milliseconds. Not available for a bonus target with bonus_list.
            - "ga": genetic algorithm baseline. "sa": legacy simulated annealing.
        region (str): Region in ["jp", "en", "tw", "kr", "cn"]
        user_data (DeckRecommendUserData): User suite data for deck recommendation
        user_data_file_path (str): File path of user suite data json
        user_data_str (str | bytes): String or bytes of user suite data json
        live_type (str): Live type in ["multi", "solo", "auto", "challenge", "challenge_auto", "mysekai"]
        music_id (int): Music ID
        music_diff (str): Music difficulty in ["easy", "normal", "hard", "expert", "master", "append"]
        event_id (int): Event ID, leave it None to use no-event or unit-attr-specificed recommendation
        event_me_unit (str): Memory-event simulation: all cards +25%, native unit characters +75% total. Mutually exclusive with other event/custom bonus selectors; marathon only.
        event_attr (str): Attribute of unit-attr-specificed recommendation, only available when event_id is None. In ["mysterious", "cute", "cool", "pure", "happy"]
        event_unit (str): Unit of unit-attr-specificed recommendation, only available when event_id is None. In ["light_sound", "idol", "street", "theme_park", "school_refusal", "piapro"]
        event_type (str): Event type of unit-attr-specificed/no-event recommendation, only available when event_id is None. In ["marathon", "cheerful_carnival"]
        world_bloom_event_turn (int): World bloom event turn, only available when event_id is None, In [1, 3]
        world_bloom_finale_turn (int): Simulated World Bloom finale turn, only available when event_id is None, In [2, 3]
        world_bloom_character_id (int): World bloom character ID, only required when event is world bloom
        challenge_live_character_id (int): Challenge live character ID, only required when live is challenge live
        limit (int): Limit of returned decks in [1, 10000], default is 10. No guarantee to return this number of decks if not enough cards
        member (int): Number of members in the deck, default is 5
        timeout_ms (int): Timeout in milliseconds, default is None
        rarity_1_config (DeckRecommendCardConfig): Card config for rarity 1
        rarity_2_config (DeckRecommendCardConfig): Card config for rarity 2
        rarity_3_config (DeckRecommendCardConfig): Card config for rarity 3
        rarity_birthday_config (DeckRecommendCardConfig): Card config for birthday cards
        rarity_4_config (DeckRecommendCardConfig): Card config for rarity 4
        single_card_configs (List[DeckRecommendSingleCardConfig]): Card config for single cards that will override rarity configs.
        support_master_max (bool): Whether to force max master rank when calculating support deck bonus.
        support_skill_max (bool): Whether to force max skill level when calculating support deck bonus.
        filter_other_unit (bool): Whether to filter out other units for banner event, default is False
        fixed_cards (List[int]): List of card IDs that always included in the deck, default is None
        fixed_characters (List[int]): List of character IDs that always included in the deck (first is always leader unless forcedLeaderCharacterId is set for final chapter), cannot be used in challenge live, default is None
        forcedLeaderCharacterId (int): Optional final chapter only leader character ID. Ignored for non-final-chapter events.
        target_bonus_list (List[int]): Optional list of exact target event bonuses (each in [0, 100000]) when target is "bonus". If omitted, target "bonus" maximizes event bonus.
        custom_bonus_character_ids (List[int]): Optional custom mixed bonus character IDs.
        custom_bonus_attr (str): Optional custom mixed bonus attr in ["mysterious", "cute", "cool", "pure", "happy"].
        custom_bonus_character_support_units (Dict[int, str]): Optional support unit constraint for virtual singer IDs in custom mixed bonus simulation.
            Keys are character IDs, values are one of ["light_sound", "idol", "street", "theme_park", "school_refusal"].
            When set, only cards with matching supportUnit or supportUnit == "none" gain character bonus.
        skill_reference_choose_strategy (str): Strategy for bfes skill reference choose in ["average", "max", "min"], default is "average"
        keep_after_training_state (bool): Whether to keep after-training state of bfes cards, default is False
        multi_unit_bonus_evaluation (str): How area item "multi_unit" effects (JP 7.0.0+, e.g. area item 56) are applied, in ["by_deck", "force_on", "force_off"], default is "by_deck" (the client's DeckUtility.IsMultiUnitDeck rule). No effect when the user's area items have no multi_unit rows
        multi_live_teammate_score_up (int): Score up of single multi-live teammate, default is None (None means copying self score up)
        multi_live_teammate_power (int): Power of single multi-live teammate, default is None (None means copying self power)
        best_skill_as_leader (bool): Whether to use the best skill card as leader, default is True
        multi_live_score_up_lower_bound (float): Lower bound of multi live score up, only available when live_type is "multi", default is 0
        skill_order_choose_strategy (str): Strategy for skill order choose in ["average", "max", "min", "specific"], default is "average"
        specific_skill_order (List[int]): Specific skill order starting from 0, only required when skill_order_choose_strategy is "specific", default is None
        music_chart (str): Content of the official SUS chart of music_id and music_diff, default is None.
            Scores are then computed from the chart instead of the music metas, and solo and
            challenge live scores are replayed note by note (all Perfect) for every skill order.
            If the chart cannot be used, the music metas are used and `chart_error` of the result
            tells the reason. Ignored for mysekai.
        micro_options (DeckRecommendMicroOptions): Micro-timing options, only used with music_chart
        sa_options (DeckRecommendSaOptions): Simulated annealing options
        ga_options (DeckRecommendGaOptions): Genetic algorithm options
    """
    target: Optional[str]
    algorithm: Optional[str]
    region: str
    user_data: Optional[DeckRecommendUserData]
    user_data_file_path: Optional[str]
    user_data_str: Optional[Union[str, bytes]]
    live_type: str
    music_id: int
    music_diff: str
    event_id: Optional[int]
    event_me_unit: Optional[str]
    event_attr: Optional[str]
    event_unit: Optional[str]
    event_type: Optional[str]
    world_bloom_event_turn: int
    world_bloom_finale_turn: Optional[int]
    world_bloom_character_id: Optional[int]
    challenge_live_character_id: Optional[int]
    limit: Optional[int]
    member: Optional[int]
    timeout_ms: Optional[int]
    rarity_1_config: Optional[DeckRecommendCardConfig]
    rarity_2_config: Optional[DeckRecommendCardConfig]
    rarity_3_config: Optional[DeckRecommendCardConfig]
    rarity_birthday_config: Optional[DeckRecommendCardConfig]
    rarity_4_config: Optional[DeckRecommendCardConfig]
    single_card_configs: Optional[List[DeckRecommendSingleCardConfig]]
    support_master_max: Optional[bool]
    support_skill_max: Optional[bool]
    filter_other_unit: Optional[bool]
    fixed_cards: Optional[List[int]]
    fixed_characters: Optional[List[int]]
    forcedLeaderCharacterId: Optional[int]
    target_bonus_list: Optional[List[int]]
    custom_bonus_character_ids: Optional[List[int]]
    custom_bonus_attr: Optional[str]
    custom_bonus_character_support_units: Optional[Dict[int, str]]
    skill_reference_choose_strategy: Optional[str]
    keep_after_training_state: Optional[bool]
    multi_unit_bonus_evaluation: Optional[str]
    multi_live_teammate_score_up: Optional[int]
    multi_live_teammate_power: Optional[int]
    best_skill_as_leader: Optional[bool]
    multi_live_score_up_lower_bound: Optional[float]
    skill_order_choose_strategy: Optional[str]
    specific_skill_order: Optional[List[int]]
    music_chart: Optional[Union[str, bytes]]
    micro_options: Optional[DeckRecommendMicroOptions]
    sa_options: Optional[DeckRecommendSaOptions]
    ga_options: Optional[DeckRecommendGaOptions]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendOptions':
        ...


class RecommendCard:
    """
    Card recommendation result
    Attributes:
        card_id (int): Card ID
        total_power (int): Total power of the card
        base_power (int): Base power of the card
        event_bonus_rate (float): Event bonus rate of the card
        master_rank (int): Master rank of the card
        level (int): Level of the card
        skill_level (int): Skill level of the card
        skill_score_up (int): Skill score up of the card
        skill_life_recovery (int): Skill life recovery of the card
        episode1_read (bool): Whether episode 1 is read
        episode2_read (bool): Whether episode 2 is read
        after_training (bool): Whether the card is after special training
        default_image (str): Default image of the card in ["original", "special_training"]
        has_canvas_bonus (bool): Whether the card has canvas bonus
    """
    card_id: int
    total_power: int
    base_power: int
    event_bonus_rate: float
    master_rank: int
    level: int
    skill_level: int
    skill_score_up: int
    skill_life_recovery: int
    episode1_read: bool
    episode2_read: bool
    after_training: bool
    default_image: str
    has_canvas_bonus: bool

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'RecommendCard':
        ...


class ChartScore:
    """
    Live score computed from the chart, for the requested skill order strategy.
    It is exact for solo and challenge live, and an estimate for multi and auto live.
    Attributes:
        score (int): Live score with every note Perfect and no micro-timing
        score_min (int): Score of the worst skill order (same as score for a specific order)
        score_max (int): Score of the best skill order (same as score for a specific order)
        micro_score (Optional[int]): Score including the expected micro-timing gain
        micro_score_max (Optional[int]): Score if every micro point succeeds
    """
    score: int
    score_min: int
    score_max: int
    micro_score: Optional[int]
    micro_score_max: Optional[int]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'ChartScore':
        ...


class MicroPoint:
    """
    A note that can be moved into a skill window
    Attributes:
        time (float): Chart time of the note in seconds
        note_type (str): One of ["normal", "long", "long_end", "flick", "long_end_flick",
            "friction", "friction_long", "friction_long_end", "friction_flick"]
        critical (bool): Whether the note is critical
        skill_index (int): Skill activation (0-5) whose window the note is moved into
        aim_ms (float): Hit time to aim at, relative to the note; negative is early
        earliest_ms (float): Start of the settle times that count, relative to the note
        latest_ms (float): End (exclusive) of the settle times that count
        success_rate (float): Probability of success
        skill_score (float): Score gained on success is
            skill_score * total power * 4 * skill score up / 100
    """
    time: float
    note_type: str
    critical: bool
    skill_index: int
    aim_ms: float
    earliest_ms: float
    latest_ms: float
    success_rate: float
    skill_score: float

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'MicroPoint':
        ...


class RecommendDeck:
    """
    Deck recommendation result
    Attributes:
        score (int): event point or challenge score of the deck
        live_score (int): Live score of the deck
        mysekai_event_point (int): event point of the deck obtained in mysekai
        total_power (int): Total power of the deck
        base_power (int): Base power of the deck
        area_item_bonus_power (int): Area item bonus power of the deck
        character_bonus_power (int): Character bonus power of the deck
        honor_bonus_power (int): Honor bonus power of the deck
        fixture_bonus_power (int): Fixture bonus power of the deck
        gate_bonus_power (int): Gate bonus power of the deck
        event_bonus_rate (float): Event bonus rate of the deck
        support_deck_bonus_rate (float): Support deck bonus rate of the deck
        multi_live_score_up (float): final score up of the deck in multi live
        chart_score (Optional[ChartScore]): Scores computed from the chart, None without a usable music_chart.
            `score` and `live_score` above are then based on it (including the expected micro-timing gain if enabled)
        support_deck_cards (List[RecommendSupportDeckCard]): World bloom support deck cards for this deck
        cards (List[RecommendCard]): List of recommended cards in the deck
    """
    score: int
    live_score: int
    mysekai_event_point: int
    total_power: int
    base_power: int
    area_item_bonus_power: int
    character_bonus_power: int
    honor_bonus_power: int
    fixture_bonus_power: int
    gate_bonus_power: int
    event_bonus_rate: float
    support_deck_bonus_rate: float
    multi_live_score_up: float
    chart_score: Optional[ChartScore]
    support_deck_cards: List['RecommendSupportDeckCard']
    cards: List[RecommendCard]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'RecommendDeck':
        ...


class RecommendSupportDeckCard:
    """
    World bloom support deck card.
    Attributes:
        card_id (int): Card ID
        bonus (float): Support deck bonus rate
        skill_level (int): Skill level used for support deck bonus
        master_rank (int): Master rank used for support deck bonus
        level (int): Card level
        after_training (bool): Whether the card is trained
        default_image (str): Card art image state
    """
    card_id: int
    bonus: float
    skill_level: int
    master_rank: int
    level: int
    after_training: bool
    default_image: str

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'RecommendSupportDeckCard':
        ...


class DeckRecommendResult:
    """
    Deck recommendation result
    Attributes:
        decks (List[RecommendDeck]): List of recommended decks
        cost_ms (float): Wall-clock time of the search algorithm itself in
            milliseconds (excludes option/user-data parsing and result conversion)
        score_source (str): "chart" if the scores come from music_chart, otherwise "music_metas"
        chart_error (Optional[str]): Why the given music_chart could not be used
        chart_error_code (Optional[str]): "parse_failed", "music_not_found" (the master data does not
            have this music difficulty) or "note_count_mismatch"; None without chart_error
        micro_points (List[MicroPoint]): Micro points of the chart when micro-timing is enabled
    """
    decks: List[RecommendDeck]
    cost_ms: float
    score_source: str
    chart_error: Optional[str]
    chart_error_code: Optional[str]
    micro_points: List[MicroPoint]

    def to_dict(self) -> Dict[str, Any]:
        ...
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DeckRecommendResult':
        ...


class SekaiDeckRecommend:
    """
    Class for event or challenge live deck recommendation  

    Example usage:
    ```
    from sekai_deck_recommend import SekaiDeckRecommend, DeckRecommendOptions
   
    sekai_deck_recommend = SekaiDeckRecommend()

    sekai_deck_recommend.update_masterdata("base/dir/of/masterdata", "jp")
    sekai_deck_recommend.update_musicmetas("file/path/of/musicmetas", "jp")

    options = DeckRecommendOptions()
    options.algorithm = "rl"
    options.region = "jp"
    options.user_data_file_path = "user/data/file/path"
    options.live_type = "multi"
    options.music_id = 74
    options.music_diff = "expert"
    options.event_id = 160
    
    result = sekai_deck_recommend.recommend(options)
    ```

    For more details about the options, please refer docstring of `DeckRecommendOptions` class.
    """

    def __init__(self) -> None:
        ...

    def update_masterdata(self, base_dir: str, region: str) -> None:
        """
        Update master data of the specific region from a local directory.
        All update_* methods are all-or-nothing: on failure the region keeps its
        previous data. Each master data file/string is limited to 512 MiB and
        music metas to 256 MiB.
        Args:
            base_dir (str): Base directory of master data
            region (str): Region in ["jp", "en", "tw", "kr", "cn"]
        """
        ...

    def update_masterdata_from_strings(self, data: Dict[str, Union[str, bytes]], region: str) -> None:
        """
        Update master data of the specific region from dictionary of string or bytes
        Args:
            data (Dict[str, bytes]): Dictionary of master data jsons in string or bytes
                example: data = {
                    "cards": "...",
                    "events": "...",
                }
            region (str): Region in ["jp", "en", "tw", "kr", "cn"]
        """
        ...

    def update_musicmetas(self, file_path: str, region: str) -> None:
        """
        Update music metas of the specific region from a local file
        Args:
            file_path (str): File path of music metas
            region (str): Region in ["jp", "en", "tw", "kr", "cn"]
        """
        ...

    def update_musicmetas_from_string(self, data: Union[str, bytes], region: str) -> None:
        """
        Update music metas of the specific region from string or bytes
        Args:
            data (bytes): String or bytes of music metas json
            region (str): Region in ["jp", "en", "tw", "kr", "cn"]
        """
        ...

    def recommend(self, options: DeckRecommendOptions) -> DeckRecommendResult:
        """
        Recommend event or challenge live decks.
        Releases the GIL during computation, so calls may run concurrently
        from multiple Python threads; updates (update_masterdata etc.) are
        internally synchronized against in-flight recommends.
        Args:
            options (DeckRecommendOptions): Options for deck recommendation
        Returns:
            DeckRecommendResult: Recommended decks sorted by score descending
        """
        ...

    def recommend_batch(self, options_list: List[DeckRecommendOptions]) -> List[DeckRecommendResult]:
        """
        Run multiple recommendations in one call and return results in input
        order. Items are independent — mix algorithms, musics, targets or live
        types freely (e.g. submit the same request with algorithm "rl" and
        "dfs" to race strategies). With engine parallelism enabled
        (set_engine_thread_count or DECK_ENGINE_THREADS) items execute
        concurrently inside the engine; otherwise they run sequentially with
        identical results. Raises on the first failed item with its index.
        """
        ...

    def get_world_bloom_support_cards(self, options: DeckRecommendOptions) -> List[RecommendSupportDeckCard]:
        """
        Get world bloom support deck cards for the specified event and character.
        Args:
            options (DeckRecommendOptions): Options with region, user data, event_id, world_bloom_event_turn, or world_bloom_finale_turn, plus a leader character.
        Returns:
            List[RecommendSupportDeckCard]: Support deck cards sorted by bonus descending
        """
        ...

    def recommend_area_items(self, options: DeckRecommendOptions, card_ids: List[int]) -> List[Dict[str, Any]]:
        """
        Recommend next area item upgrades for a fixed deck, sorted by power gain per coin.
        Args:
            options (DeckRecommendOptions): Options with region and user data.
            card_ids (List[int]): Card IDs in the fixed deck.
        """
        ...

    def recommend_music(self, options: DeckRecommendOptions, deck: RecommendDeck) -> List[Dict[str, Any]]:
        """
        Calculate live score and event point for every loaded music meta using an already calculated deck.
        Args:
            options (DeckRecommendOptions): Options with region, live_type, and optional event_id/event_type plus skill order settings.
            deck (RecommendDeck): Deck returned by recommend(). Must have 1-5 cards,
                total_power in [0, 10000000], skill_score_up in [0, 1000],
                skill_life_recovery in [0, 10000] and finite bonus rates.
        """
        ...

    def calculate_exact_live(
        self,
        region: str,
        power: int,
        skills: List[float],
        live_type: str,
        music_score_json: str,
        multi_sum_power: int = 0,
        fever_music_score_json: Optional[str] = None,
        play_level: Optional[int] = None,
    ) -> Dict[str, Any]:
        """
        Calculate the all-PERFECT live score note by note from a parsed music score JSON,
        with the game's formula and float32 rounding.
        Every live type is scored as an all-PERFECT play, including "auto" and "challenge_auto".
        Args:
            region (str): Region whose ingameNotes and ingameCombos master data is loaded.
            power (int): The player's total power, in [1, 10000000].
            skills (List[float]): Score-up percentage of each skill event in chart order
                (100 = +100%); must be finite. A skill is active in [start, start + 5) seconds,
                checked 8 ms after a note's time because the game settles a note on the next
                frame. Overlapping skills add up, and entries beyond the chart's skill events
                are ignored. In multi live each entry is the aggregate rate of one activation:
                the leader's rate plus 20% of each other member's.
            live_type (str): Any live type except "mysekai". "multi" and "cheerful" add Fever
                and Praise.
            music_score_json (str): {"notes": [{"time", "type", "longId"}], "skills": [{"time"}],
                "fevers": [{"time"}]}, at most 64 MiB. Times are in seconds, notes are in play
                order, type is an ingameNotes id, and the latest of fevers is the Fever start.
            multi_sum_power (int): Total power of the room, used for Praise.
                If not positive, power * 5 is used.
            fever_music_score_json (Optional[str]): Chart that sets the Fever window
                instead of music_score_json.
            play_level (Optional[int]): Play level of the chart, in [1, 100]. The base score is
                multiplied by 1 + (play_level - 5) * 0.005; if omitted that factor stays 1, which
                is lower than the game's score for a chart above level 5.
        Returns:
            Dict with total (rounded down note scores plus active_bonus), active_bonus
            (5 Praises of floor(0.015 * room power) each; 0 outside multi live) and notes, one
            entry per note: note_coefficient, combo_coefficient, judge_coefficient,
            effect_bonuses (the active skill percentages, then 50 while Fever is active; skills
            add up, Fever multiplies the finished note score by 1.5) and score.
        """
        ...


def set_engine_thread_count(threads: int) -> None:
    """
    Set engine-internal parallelism at runtime (overrides the
    DECK_ENGINE_THREADS environment variable; 0 = fall back to the env var,
    1 = fully serial). Clamped to hardware concurrency. Serial mode is
    bit-identical to historical behavior.
    """
    ...
