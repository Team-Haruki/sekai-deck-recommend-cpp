"""Engine-side robustness tests: malformed masterdata/options must give readable errors, never crashes."""

import itertools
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


class XbbConstraintTests(EngineRobustnessBase):
    def test_required_characters_with_fixed_cards_and_free_slots(self):
        data = pinned_marathon_master_data()
        cards = {1000 + i: ch for i, ch in enumerate((1, 5, 9, 13, 17, 2) * 2)}
        candidates = [wl3_test_card(cid, ch) for cid, ch in cards.items()]
        # Distinct subset sums make the exact Top-K order independent of tie handling.
        for i, card in enumerate(candidates):
            card["cardParameters"][0]["power"] += 1 << i
        data["eventDeckBonuses"] = "[]"
        data["eventCards"] = json.dumps([
            {"id": cid, "eventId": PINNED_EVENT_ID, "cardId": cid, "bonusRate": 1 << i, "leaderBonusRate": 0}
            for i, cid in enumerate(cards)
        ])
        add_cards(data, candidates)
        engine = self.make_engine(data)
        for required, fixed in (([], []), ([1, 5, 9, 13, 17], []), ([1, 9, 13], [1000]), ([9, 5], [1004])):
            valid = []
            for ids in itertools.combinations(cards, 5):
                chars = {cards[cid] for cid in ids}
                if len(chars) == 5 and chars.issuperset(required) and set(ids).issuperset(fixed):
                    valid.append(ids)
            valid.sort(key=lambda ids: sum(1 << (cid - 1000) for cid in ids), reverse=True)
            for target in ("power", "bonus"):
                with self.subTest(required=required, fixed=fixed, target=target):
                    options = self.options(
                        cards, algorithm="xbb", target=target, limit=10,
                        fixed_characters=required, fixed_cards=fixed,
                    )
                    decks = engine.recommend(options).decks
                    self.assertEqual([tuple(sorted(c.card_id for c in d.cards)) for d in decks], valid[:10])
                    if required:
                        self.assertTrue(all(cards[d.cards[0].card_id] == required[0] for d in decks))

    def test_all_required_characters_honor_timeout(self):
        data = pinned_marathon_master_data()
        required = [1, 5, 9, 13, 17]
        cards = {1000 + i: ch for i, ch in enumerate(required * 8)}
        add_cards(data, [wl3_test_card(cid, ch) for cid, ch in cards.items()])
        engine = self.make_engine(data)
        # With no free slots, all 8**5 choices go through the required-character loop.
        # Check for partial results without asserting wall time on a shared runner.
        options = self.options(cards, algorithm="xbb", fixed_characters=required, limit=10000, timeout_ms=1)
        decks = engine.recommend(options).decks
        self.assertGreater(len(decks), 0)
        self.assertLess(len(decks), options.limit)


class XbbSkillSlotBoundTests(EngineRobustnessBase):
    """A short list must be the head of the full list.

    With `limit` above the number of decks XBB never prunes, so the full list is exact
    whatever the bounds are. Up to v0.6.2 these requests returned a worse deck for a
    small `limit`, because a bound assumed which skill could fill which slot:

    - solo/auto with a fixed leader: the highest-rate slot can hold a skill above the leader's;
    - solo with a repeated index in `specific_skill_order`: one card fills several slots;
    - multi with `specific_skill_order` and a teammate score-up: the player's own skill can
      fill more than one slot.
    """

    SPIKE = [0.02, 0.02, 0.02, 0.02, 0.12, 0.05]
    # name: ({card_id: (character_id, power, score_up)}, skill rates, options)
    CASES = {
        "solo best order, fixed leader": (
            {1: (1, 60000, 70), 2: (2, 60000, 70), 3: (3, 60000, 70), 4: (4, 60000, 70), 5: (5, 60000, 70), 6: (5, 48000, 150)},
            SPIKE,
            {"live_type": "solo", "skill_order_choose_strategy": "max", "fixed_characters": [1]},
        ),
        "solo average order, fixed leader": (
            {1: (1, 42000, 60), 2: (2, 51000, 160), 3: (3, 45000, 150), 4: (4, 64998, 150), 5: (5, 66999, 80), 6: (6, 48000, 120)},
            [0.02, 0.04, 0.02, 0.15, 0.04, 0.02],
            {"live_type": "solo", "skill_order_choose_strategy": "average", "fixed_characters": [1]},
        ),
        "auto best order, fixed leader, four members": (
            {1: (1, 46998, 60), 2: (2, 58998, 100), 3: (3, 45000, 150), 4: (4, 42999, 150), 5: (5, 60000, 80), 6: (6, 64998, 60), 7: (1, 46998, 80)},
            [0.02, 0.03, 0.04, 0.2, 0.04, 0.04],
            {"live_type": "auto", "skill_order_choose_strategy": "max", "fixed_characters": [1], "member": 4},
        ),
        "solo specific order with a repeated index": (
            {1: (1, 51000, 100), 2: (2, 43998, 70), 3: (3, 61998, 60), 4: (4, 42000, 70), 5: (5, 46998, 160), 6: (6, 55998, 70), 7: (1, 51999, 150)},
            [0.02, 0.2, 0.03, 0.03, 0.03, 0.03],
            {"live_type": "solo", "skill_order_choose_strategy": "specific", "specific_skill_order": [3, 0, 3, 1, 0]},
        ),
        "multi specific order, teammate score up": (
            {1: (1, 43998, 100), 2: (2, 60000, 60), 3: (3, 42000, 160), 4: (4, 57000, 60), 5: (5, 51000, 120), 6: (6, 40998, 120), 7: (1, 45999, 60), 8: (2, 42000, 100)},
            [0.03, 0.02, 0.02, 0.02, 0.1, 0.03],
            {"live_type": "multi", "skill_order_choose_strategy": "specific", "specific_skill_order": [0, 0, 0, 2, 0], "multi_live_teammate_score_up": 10},
        ),
    }

    def engine_for(self, cards, rates):
        data = pinned_marathon_master_data()
        master_cards, skills = [], {}
        for card_id, (character_id, power, score_up) in cards.items():
            card = wl3_test_card(card_id, character_id)
            card["skillId"] = score_up
            for parameter in card["cardParameters"]:
                parameter["power"] = power // 3
            master_cards.append(card)
            skills[score_up] = {
                "id": score_up,
                "skillEffects": [
                    {
                        "id": score_up,
                        "skillEffectType": "score_up",
                        "skillEffectDetails": [{"id": score_up, "level": 1, "activateEffectValue": score_up}],
                    }
                ],
            }
        data["cards"] = json.dumps(master_cards)
        data["skills"] = json.dumps(list(skills.values()))
        data["eventCards"] = "[]"
        data["eventDeckBonuses"] = "[]"
        metas = json.loads(music_metas())
        for key in ("skill_score_solo", "skill_score_auto", "skill_score_multi"):
            metas[0][key] = rates
        return self.make_engine(data, json.dumps(metas))

    def test_short_list_is_the_head_of_the_full_list(self):
        for name, (cards, rates, extra) in self.CASES.items():
            engine = self.engine_for(cards, rates)
            owned = {card_id: character_id for card_id, (character_id, _, _) in cards.items()}

            def keys(limit, algorithm="xbb"):
                options = self.options(owned, algorithm=algorithm, limit=limit, **extra)
                return [(deck.score, deck.live_score) for deck in engine.recommend(options).decks]

            full = keys(100)
            self.assertGreater(len(full), 1, name)
            self.assertLess(len(full), 100, name)
            for limit in (1, 2, 3):
                with self.subTest(case=name, limit=limit):
                    self.assertEqual(keys(limit), full[:limit])
            # A specific order indexes deck positions, and each algorithm arranges the non-leader
            # cards its own way, so only the other orders are comparable across algorithms.
            if "specific_skill_order" not in extra:
                with self.subTest(case=name, algorithm="dfs"):
                    self.assertEqual(keys(1, "dfs"), full[:1])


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
