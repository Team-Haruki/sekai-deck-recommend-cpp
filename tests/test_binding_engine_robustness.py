"""Engine-side robustness tests: malformed masterdata/options must give readable errors, never crashes."""

import json
import math
import threading
import unittest

from test_binding_smoke import (
    PINNED_EVENT_ID,
    binding,
    bloom_festival_master_data,
    pinned_marathon_master_data,
    wl3_rule_master_data,
    wl3_test_card,
)


def music_metas(length=6, music_id=1):
    return json.dumps(
        [
            {
                "music_id": music_id,
                "difficulty": "expert",
                "music_time": 100,
                "event_rate": 100,
                "base_score": 1,
                "base_score_auto": 1,
                "skill_score_solo": [0.1] * length,
                "skill_score_auto": [0.1] * length,
                "skill_score_multi": [0.1] * length,
                "fever_score": 0,
                "fever_end_time": 0,
                "tap_count": 100,
            }
        ]
    )


def user_data(cards, honors=()):
    """cards: {card_id: character_id}"""
    return json.dumps(
        {
            "userGamedata": {"userId": 1},
            "userAreas": [],
            "userCards": [
                {
                    "userId": 1,
                    "cardId": card_id,
                    "level": 1,
                    "skillLevel": 1,
                    "masterRank": 0,
                    "specialTrainingStatus": "not_doing",
                    "defaultImage": "original",
                    "episodes": [],
                }
                for card_id in sorted(cards)
            ],
            "userChallengeLiveSoloDecks": [],
            "userCharacters": [
                {"characterId": character_id, "characterRank": 1}
                for character_id in sorted(set(cards.values()))
            ],
            "userDecks": [],
            "userHonors": [{"honorId": honor_id, "level": 1} for honor_id in honors],
            "userMysekaiCanvases": [],
            "userMysekaiFixtureGameCharacterPerformanceBonuses": [],
            "userMysekaiGates": [],
            "userWorldBloomSupportDecks": [],
        }
    ).encode()


def add_cards(data, cards):
    """cards: list of dicts produced by wl3_test_card"""
    existing = json.loads(data["cards"])
    existing.extend(cards)
    data["cards"] = json.dumps(existing)


def add_character(data, character_id, unit):
    characters = json.loads(data["gameCharacters"])
    characters.append({"id": character_id, "unit": unit})
    data["gameCharacters"] = json.dumps(characters)
    ranks = json.loads(data["characterRanks"])
    ranks.append({"id": character_id, "characterId": character_id, "characterRank": 1})
    data["characterRanks"] = json.dumps(ranks)


class EngineRobustnessBase(unittest.TestCase):
    def make_engine(self, master_data, metas=None):
        engine = binding.SekaiDeckRecommend()
        engine.update_masterdata_from_strings(master_data, "jp")
        engine.update_musicmetas_from_string(metas or music_metas(), "jp")
        return engine

    def options(self, cards, **extra):
        options = {
            "region": "jp",
            "user_data_str": user_data(cards),
            "live_type": "multi",
            "music_id": 1,
            "music_diff": "expert",
            "event_id": PINNED_EVENT_ID,
            "target": "score",
            "algorithm": "dfs",
            "limit": 1,
            "timeout_ms": 2000,
        }
        options.update(extra)
        return binding.DeckRecommendOptions.from_dict({key: value for key, value in options.items() if value is not None})

    def base_cards(self):
        return {card_id: character_id for card_id, character_id in zip(range(1, 6), (1, 5, 9, 13, 17))}


class CardEnumRangeTests(EngineRobustnessBase):
    """Issues 3/9: character ids, units and attrs index fixed-size arrays in the hot path.

    Unsupported cards (for example from a game update adding a character, unit or
    attribute) are left out of the card pool instead of failing the request."""

    def assert_skipped(self, engine, cards, skipped_card, **extra):
        for algorithm in ("dfs", "ga", "sa", "xbb"):
            with self.subTest(card=skipped_card, algorithm=algorithm):
                decks = engine.recommend(self.options(cards, algorithm=algorithm, limit=5, **extra)).decks
                self.assertTrue(decks)
                self.assertNotIn(skipped_card, {card.card_id for deck in decks for card in deck.cards})

    def test_out_of_range_character_id_is_skipped(self):
        for character_id in (27, 40, 64):
            data = pinned_marathon_master_data()
            add_character(data, character_id, "idol")
            add_cards(data, [wl3_test_card(900, character_id)])
            cards = self.base_cards()
            cards[900] = character_id
            self.assert_skipped(self.make_engine(data), cards, 900)

    def test_unknown_character_unit_is_skipped(self):
        data = pinned_marathon_master_data()
        characters = json.loads(data["gameCharacters"])
        for character in characters:
            if character["id"] == 1:
                character["unit"] = "robustness_unknown_unit"
        data["gameCharacters"] = json.dumps(characters)
        self.assert_skipped(self.make_engine(data), self.base_cards(), 1, member=4)

    def test_unknown_support_unit_is_skipped(self):
        data = pinned_marathon_master_data()
        add_cards(data, [wl3_test_card(901, 21, "robustness_unknown_support_unit")])
        cards = self.base_cards()
        cards[901] = 21
        self.assert_skipped(self.make_engine(data), cards, 901)

    def test_unknown_attr_is_skipped(self):
        # 多个未知属性串让枚举值超过属性计数表的大小，第一个也必须被跳过
        for index in range(4):
            data = pinned_marathon_master_data()
            card = wl3_test_card(902, 2)
            card["attr"] = f"robustness_attr_{index}"
            add_cards(data, [card])
            cards = self.base_cards()
            cards[902] = 2
            self.assert_skipped(self.make_engine(data), cards, 902)


class SingleCardDeckTests(EngineRobustnessBase):
    """Issue 12: a 1-card challenge deck with an absorb skill has no member to absorb from."""

    def test_single_absorb_card_challenge_deck(self):
        engine = self.make_engine(bloom_festival_master_data())
        for strategy in ("average", "max", "min"):
            for algorithm in ("dfs", "ga", "dfs_ga", "sa", "xbb"):
                with self.subTest(strategy=strategy, algorithm=algorithm):
                    options = self.options(
                        {1: 1},
                        live_type="challenge",
                        challenge_live_character_id=1,
                        algorithm=algorithm,
                        skill_reference_choose_strategy=strategy,
                        event_id=None,
                    )
                    deck = engine.recommend(options).decks[0]
                    self.assertTrue(math.isfinite(deck.score))
                    self.assertGreater(deck.score, 0)
                    self.assertTrue(all(math.isfinite(card.skill_score_up) for card in deck.cards))
                    # 没有可吸取的成员：只剩基础80%
                    self.assertEqual(deck.cards[0].skill_score_up, 80)


class LiveInputTests(EngineRobustnessBase):
    """Issue 10 and related live-score bounds."""

    def test_short_music_meta_skill_scores_are_skipped(self):
        # 只跳过不完整的那一条，其他歌曲照常可用
        engine = self.make_engine(pinned_marathon_master_data())
        metas = json.loads(music_metas(length=5, music_id=7)) + json.loads(music_metas(length=6, music_id=1))
        engine.update_musicmetas_from_string(json.dumps(metas), "jp")
        self.assertTrue(engine.recommend(self.options(self.base_cards())).decks)
        with self.assertRaisesRegex(Exception, "[Mm]usic meta"):
            engine.recommend(self.options(self.base_cards(), music_id=7))

    def test_empty_deck_live_score_is_rejected(self):
        engine = self.make_engine(pinned_marathon_master_data())
        options = self.options(self.base_cards())
        with self.assertRaisesRegex(Exception, "1-5 cards"):
            engine.recommend_music(options, binding.RecommendDeck())

    def test_small_member_multi_live_dfs_bound(self):
        # member<5的多人live：DFS乐观上界曾按9个技能位越界读取歌曲技能分数表
        engine = self.make_engine(pinned_marathon_master_data())
        cards = {card_id: character_id for card_id, character_id in [(1, 1), (2, 5), (3, 9), (4, 13), (5, 17), (6, 2), (7, 6)]}
        for member in (2, 3, 4):
            with self.subTest(member=member):
                dfs = engine.recommend(self.options(cards, member=member, limit=3)).decks
                xbb = engine.recommend(self.options(cards, member=member, limit=3, algorithm="xbb")).decks
                self.assertEqual([deck.score for deck in dfs], [deck.score for deck in xbb])


class BonusTargetTests(EngineRobustnessBase):
    """Issue 14: bonus list search cannot honour fixed cards/characters."""

    def test_bonus_list_with_fixed_cards_is_rejected(self):
        engine = self.make_engine(pinned_marathon_master_data())
        for extra in ({"fixed_cards": [1]}, {"fixed_characters": [1]}):
            with self.subTest(extra=extra):
                options = self.options(self.base_cards(), target="bonus", target_bonus_list=[100], **extra)
                with self.assertRaisesRegex(Exception, "does not support fixed cards or fixed characters"):
                    engine.recommend(options)

    def test_bonus_list_still_works_without_fixed_cards(self):
        engine = self.make_engine(pinned_marathon_master_data())
        decks = engine.recommend(self.options(self.base_cards(), target="bonus", target_bonus_list=[1000], limit=5)).decks
        self.assertIsInstance(decks, list)


class MasterDataNumberParsingTests(EngineRobustnessBase):
    """Issue 13: digits parsed out of masterdata strings must not throw raw std::stoi errors."""

    def test_overflowing_honor_digits_load(self):
        data = wl3_rule_master_data()
        honors = json.loads(data["honors"])
        honors.extend(
            [
                {
                    "id": 401,
                    "assetbundleName": "honor_top_99999999999999999999_event_wl_3rd_part1_cp1",
                    "levels": [{"honorId": 401, "level": 1, "bonus": 0}],
                },
                {
                    "id": 402,
                    "assetbundleName": "honor_top_000100_event_wl_3rd_part99999999999999999999_cp1",
                    "levels": [{"honorId": 402, "level": 1, "bonus": 0}],
                },
                {
                    "id": 403,
                    "assetbundleName": "honor_top_000100_event_wl_3rd_part1_cp99999999999999999999",
                    "levels": [{"honorId": 403, "level": 1, "bonus": 0}],
                },
                {
                    "id": 404,
                    "honorRarity": "high",
                    "assetbundleName": "honor_event_wl_2nd_lightsound_cp99999999999999999999",
                    "levels": [{"honorId": 404, "level": 1, "bonus": 0}],
                },
            ]
        )
        data["honors"] = json.dumps(honors)
        engine = self.make_engine(data)
        options = self.options(
            {1: 1, 2: 5, 3: 9, 4: 13, 5: 17},
            event_id=None,
            target="power",
        )
        options.user_data_str = user_data({1: 1, 2: 5, 3: 9, 4: 13, 5: 17}, honors=(401, 402, 403, 404))
        self.assertTrue(engine.recommend(options).decks)

    def test_event_score_ceiling_must_be_a_whole_number(self):
        for value in ("12abc", "99999999999999999999", "-5", ""):
            with self.subTest(value=value):
                data = pinned_marathon_master_data()
                data["configs"] = json.dumps([{"configKey": "event_score_ceiling", "value": value}])
                engine = self.make_engine(data)
                with self.assertRaisesRegex(Exception, "Invalid configs.event_score_ceiling value"):
                    engine.recommend(self.options(self.base_cards()))


class GaOptionTests(EngineRobustnessBase):
    """Issue 7: GA sizes that would make uniform_int_distribution(0, -1) must be rejected."""

    def test_invalid_ga_sizes_are_rejected(self):
        engine = self.make_engine(pinned_marathon_master_data())
        for field, value in (("parent_size", 0), ("pop_size", 0), ("elite_size", -1)):
            with self.subTest(field=field):
                ga = binding.DeckRecommendGaOptions()
                setattr(ga, field, value)
                options = self.options(self.base_cards(), algorithm="ga")
                options.ga_options = ga
                with self.assertRaisesRegex(Exception, "(?i)(ga|pop|parent|elite).*size"):
                    engine.recommend(options)

    def test_tiny_ga_population_runs(self):
        engine = self.make_engine(pinned_marathon_master_data())
        ga = binding.DeckRecommendGaOptions()
        ga.seed = 1
        ga.pop_size = 1
        ga.parent_size = 1
        options = self.options(self.base_cards(), algorithm="ga")
        options.ga_options = ga
        self.assertTrue(engine.recommend(options).decks)


class ParallelErrorTests(EngineRobustnessBase):
    """Issue 16: a failure inside the thread pool reports the same error as the serial loop."""

    def tearDown(self):
        binding.set_engine_thread_count(0)

    def test_parallel_card_errors_report_first_failing_card(self):
        # 三张卡的角色在gameCharacters中不存在，各自抛出带角色ID的错误；串行时总是先遇到1100
        data = pinned_marathon_master_data()
        bad = {1100: 50, 1150: 51, 1199: 52}
        cards = {}
        extra = []
        for card_id in range(1000, 1200):
            character_id = bad.get(card_id, (card_id % 20) + 1)
            extra.append(wl3_test_card(card_id, character_id))
            cards[card_id] = character_id
        add_cards(data, extra)
        engine = self.make_engine(data)
        options = self.options(cards)
        for threads in (1, 4, 8):
            binding.set_engine_thread_count(threads)
            for _ in range(20):
                with self.subTest(threads=threads):
                    with self.assertRaisesRegex(Exception, "characterId=50$"):
                        engine.recommend(options)


class EnumMapConcurrencyTests(unittest.TestCase):
    """Issue 2: concurrent loads that insert new enum strings must not corrupt the shared enum maps."""

    def test_concurrent_masterdata_loads_with_new_enum_strings(self):
        errors = []

        def worker(region, worker_index):
            engine = binding.SekaiDeckRecommend()
            try:
                for iteration in range(15):
                    data = pinned_marathon_master_data()
                    cards = json.loads(data["cards"])
                    for card in cards:
                        card["cardRarityType"] = f"robustness_rarity_{worker_index}_{iteration}_{card['id']}"
                    data["cards"] = json.dumps(cards)
                    data["areas"] = json.dumps(
                        [
                            {"id": index, "areaType": f"robustness_area_{worker_index}_{iteration}_{index}", "viewType": "robustness_view"}
                            for index in range(20)
                        ]
                    )
                    engine.update_masterdata_from_strings(data, region)
            except Exception as exc:  # pragma: no cover - reported below
                errors.append(exc)

        threads = [
            threading.Thread(target=worker, args=(region, index))
            for index, region in enumerate(("jp", "en", "tw", "kr", "cn"))
        ]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(errors, [])


if __name__ == "__main__":
    unittest.main()
