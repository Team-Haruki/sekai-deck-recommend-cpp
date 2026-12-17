import importlib
import json
import math
import os
import struct
import sys
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[1]
binding_dir = os.environ.get("SEKAI_BINDING_DIR")
if binding_dir:
    sys.path.insert(0, binding_dir)

binding = importlib.import_module("sekai_deck_recommend")
binding.init_data_path(str(REPO_ROOT / "data"))

REQUIRED_MASTER_DATA_KEYS = """
areaItemLevels areaItems areas cardEpisodes cards cardRarities characterRanks
eventCards eventDeckBonuses eventExchangeSummaries events eventItems
eventRarityBonusRates gameCharacters gameCharacterUnits honors masterLessons
musicDifficulties musics musicVocals shopItems skills
worldBloomDifferentAttributeBonuses worldBlooms worldBloomSupportDeckBonuses
""".split()

OPTIONAL_MASTER_DATA_KEYS = """
worldBloomSupportDeckUnitEventLimitedBonuses cardMysekaiCanvasBonuses
eventCardBonusLimits eventHonorBonuses
eventMysekaiFixtureGameCharacterPerformanceBonusLimits eventSkillScoreUpLimits
ingameCombos ingameNotes mysekaiFixtureGameCharacterGroups
mysekaiFixtureGameCharacterGroupPerformanceBonuses mysekaiGates mysekaiGateLevels
""".split()


def empty_master_data():
    return {key: "[]" for key in REQUIRED_MASTER_DATA_KEYS + OPTIONAL_MASTER_DATA_KEYS}


def empty_user_data():
    return json.dumps(
        {
            "userGamedata": {},
            "userAreas": [],
            "userCards": [],
            "userCharacters": [],
            "userHonors": [],
            "userMysekaiCanvases": [],
            "userMysekaiFixtureGameCharacterPerformanceBonuses": [],
            "userMysekaiGates": [],
        }
    )


WL3_TEST_CARD_CHARACTERS = {
    1: 1,
    2: 5,
    3: 9,
    4: 13,
    5: 17,
    6: 2,
    7: 6,
    8: 21,
    201: 1,
    202: 1,
    203: 1,
}


def wl3_test_unit(character_id):
    if character_id > 20:
        return "piapro"
    return ("light_sound", "idol", "street", "theme_park", "school_refusal")[(character_id - 1) // 4]


def wl3_test_card(card_id, character_id, support_unit="none"):
    return {
        "id": card_id,
        "characterId": character_id,
        "cardRarityType": "rarity_4",
        "attr": "cute",
        "supportUnit": support_unit,
        "skillId": 1,
        "cardParameters": [
            {"cardLevel": 1, "cardParameterType": parameter, "power": 30000}
            for parameter in ("param1", "param2", "param3")
        ],
    }


def wl3_rule_master_data():
    data = empty_master_data()
    characters = [
        {"id": character_id, "unit": wl3_test_unit(character_id)}
        for character_id in range(1, 27)
    ]
    character_units = [
        {
            "id": character_id,
            "gameCharacterId": character_id,
            "unit": wl3_test_unit(character_id),
        }
        for character_id in range(1, 27)
    ]
    character_units.append(
        {"id": 101, "gameCharacterId": 21, "unit": "light_sound"}
    )
    cards = [
        wl3_test_card(card_id, character_id, "light_sound" if card_id == 8 else "none")
        for card_id, character_id in WL3_TEST_CARD_CHARACTERS.items()
    ]
    data.update(
        {
            "cards": json.dumps(cards),
            "cardRarities": json.dumps(
                [
                    {
                        "cardRarityType": "rarity_4",
                        "maxLevel": 1,
                        "trainingMaxLevel": 1,
                        "maxSkillLevel": 1,
                    }
                ]
            ),
            "characterRanks": json.dumps(
                [
                    {
                        "id": character_id,
                        "characterId": character_id,
                        "characterRank": 1,
                    }
                    for character_id in range(1, 27)
                ]
            ),
            "eventCards": json.dumps(
                [
                    {
                        "id": card_id,
                        "eventId": 202,
                        "cardId": card_id,
                        "bonusRate": 30,
                        "leaderBonusRate": 0,
                    }
                    for card_id in range(1, 9)
                ]
            ),
            "eventRarityBonusRates": json.dumps(
                [
                    {
                        "id": 1,
                        "cardRarityType": "rarity_4",
                        "masterRank": 0,
                        "bonusRate": 10,
                    }
                ]
            ),
            "events": json.dumps(
                [
                    {"id": 163, "eventType": "world_bloom"},
                    {"id": 202, "eventType": "world_bloom"},
                ]
            ),
            "gameCharacters": json.dumps(characters),
            "gameCharacterUnits": json.dumps(character_units),
            "honors": json.dumps(
                [
                    {
                        "id": 301,
                        "assetbundleName": "honor_top_001000_event_wl_3rd_part1_cp1",
                        "levels": [{"honorId": 301, "level": 1, "bonus": 0}],
                    },
                    {
                        "id": 302,
                        "assetbundleName": "honor_top_001000_event_wl_2nd_part1_cp1",
                        "levels": [{"honorId": 302, "level": 1, "bonus": 0}],
                    },
                ]
            ),
            "skills": json.dumps(
                [
                    {
                        "id": 1,
                        "skillEffects": [
                            {
                                "id": 1,
                                "skillEffectType": "score_up",
                                "skillEffectDetails": [
                                    {
                                        "id": 1,
                                        "level": 1,
                                        "activateEffectValue": 200,
                                    }
                                ],
                            }
                        ],
                    }
                ]
            ),
            "worldBloomDifferentAttributeBonuses": json.dumps(
                [{"attributeCount": count, "bonusRate": 0} for count in range(1, 6)]
            ),
            "worldBlooms": json.dumps(
                [
                    {
                        "id": 1,
                        "eventId": 202,
                        "gameCharacterId": 1,
                        "chapterNo": 1,
                        "worldBloomChapterType": "game_character",
                    },
                    {
                        "id": 2,
                        "eventId": 163,
                        "gameCharacterId": 1,
                        "chapterNo": 1,
                        "worldBloomChapterType": "game_character",
                    }
                ]
            ),
            "worldBloomSupportDeckUnitEventLimitedBonuses": json.dumps(
                [
                    {
                        "id": 1,
                        "eventId": 202,
                        "gameCharacterId": 1,
                        "cardId": 201,
                        "bonusRate": 20,
                    },
                    {
                        "id": 2,
                        "eventId": 163,
                        "gameCharacterId": 1,
                        "cardId": 203,
                        "bonusRate": 20,
                    },
                ]
            ),
        }
    )
    return data


def wl3_test_user_data(card_ids, fixture_rate=100, honor_ids=()):
    character_ids = sorted({WL3_TEST_CARD_CHARACTERS[card_id] for card_id in card_ids})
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
                for card_id in card_ids
            ],
            "userChallengeLiveSoloDecks": [],
            "userCharacters": [
                {"characterId": character_id, "characterRank": 1}
                for character_id in character_ids
            ],
            "userDecks": [],
            "userHonors": [
                {"honorId": honor_id, "level": 1} for honor_id in honor_ids
            ],
            "userMysekaiCanvases": [],
            "userMysekaiFixtureGameCharacterPerformanceBonuses": [
                {
                    "gameCharacterId": character_id,
                    "totalBonusRate": fixture_rate,
                }
                for character_id in character_ids
            ],
            "userMysekaiGates": [],
            "userWorldBloomSupportDecks": [],
        }
    ).encode()


class BindingSmokeTests(unittest.TestCase):
    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()

    def load_region(self, *, music=True):
        self.engine.update_masterdata_from_strings(empty_master_data(), "jp")
        if music:
            self.engine.update_musicmetas_from_string("{}", "jp")

    def test_updates_and_copies_region_data(self):
        self.load_region()
        copied = binding.SekaiDeckRecommend(self.engine)
        self.assertIsInstance(copied, binding.SekaiDeckRecommend)

    def test_snapshot_requires_master_data(self):
        options = binding.DeckRecommendOptions()
        options.region = "jp"
        options.live_type = "invalid"
        deck = binding.RecommendDeck()
        with self.assertRaisesRegex(ValueError, "Master data not found"):
            self.engine.recommend_music(options, deck)

    def test_snapshot_requires_music_metas(self):
        self.load_region(music=False)
        options = binding.DeckRecommendOptions()
        options.region = "jp"
        options.live_type = "invalid"
        deck = binding.RecommendDeck()
        with self.assertRaisesRegex(ValueError, "Music metas not found"):
            self.engine.recommend_music(options, deck)

    def test_snapshot_supplies_consistent_region_data(self):
        self.load_region()
        options = binding.DeckRecommendOptions()
        options.region = "jp"
        options.live_type = "invalid"
        deck = binding.RecommendDeck()
        with self.assertRaisesRegex(ValueError, "Invalid live type"):
            self.engine.recommend_music(options, deck)

    def test_recommend_options_use_region_snapshot(self):
        self.load_region()
        options = binding.DeckRecommendOptions()
        options.region = "jp"
        options.user_data_str = empty_user_data()
        options.live_type = "invalid"
        with self.assertRaisesRegex(ValueError, "Invalid live type"):
            self.engine.recommend(options)

    def test_support_cards_use_region_snapshot(self):
        self.load_region()
        options = binding.DeckRecommendOptions()
        options.region = "jp"
        options.user_data_str = empty_user_data()
        options.event_id = 1
        options.world_bloom_character_id = 1
        self.assertEqual(self.engine.get_world_bloom_support_cards(options), [])

    def test_exact_live_validates_after_snapshot(self):
        self.load_region()
        with self.assertRaisesRegex(ValueError, "Invalid live type"):
            self.engine.calculate_exact_live("jp", 1, [], "invalid", "{}")


class WorldBloom3FinaleRuleTests(unittest.TestCase):
    def setUp(self):
        self.init_region("jp")

    def init_region(self, region):
        self.region = region
        self.engine = binding.SekaiDeckRecommend()
        self.engine.update_masterdata_from_strings(wl3_rule_master_data(), region)
        self.engine.update_musicmetas_from_string(
            json.dumps(
                [
                    {
                        "music_id": 1,
                        "difficulty": "expert",
                        "music_time": 100,
                        "event_rate": 100,
                        "base_score": 1,
                        "base_score_auto": 1,
                        "skill_score_solo": [0] * 6,
                        "skill_score_auto": [0] * 6,
                        "skill_score_multi": [0] * 6,
                        "fever_score": 0,
                        "fever_end_time": 0,
                        "tap_count": 100,
                    }
                ]
            ),
            region,
        )

    def recommend(self, card_ids, leader, *, finale=True, honor_ids=(), event_id=None):
        event_options = (
            {"world_bloom_finale_turn": 3, "forcedLeaderCharacterId": leader}
            if finale
            else {"world_bloom_event_turn": 3, "world_bloom_character_id": leader}
        )
        if event_id is not None:
            event_options = {"event_id": event_id, "world_bloom_character_id": leader}
        options = binding.DeckRecommendOptions.from_dict(
            {
                "region": self.region,
                "user_data_str": wl3_test_user_data(card_ids, honor_ids=honor_ids),
                "live_type": "multi",
                "music_id": 1,
                "music_diff": "expert",
                "target": "power",
                "algorithm": "dfs",
                "limit": 1,
                "fixed_cards": card_ids,
                **event_options,
            }
        )
        return self.engine.recommend(options).decks[0]

    def test_shuffle_unit_bonus_and_five_event_members(self):
        cases = (
            ([1, 6, 2, 7, 3], 1, 230),
            ([1, 6, 2, 3, 4], 1, 250),
            ([1, 2, 3, 4, 5], 1, 270),
            # Card 8 is a virtual singer with a light_sound support unit. It
            # still counts as piapro, making this a five-unit deck.
            ([8, 2, 3, 4, 5], 21, 270),
        )
        for card_ids, leader, expected_bonus in cases:
            with self.subTest(card_ids=card_ids):
                deck = self.recommend(card_ids, leader)
                self.assertEqual(deck.event_bonus_rate, expected_bonus)
                self.assertEqual(
                    sorted(card.event_bonus_rate for card in deck.cards),
                    [40, 40, 40, 40, 60],
                )

    def test_event_skill_cap_uses_master_value_in_all_regions(self):
        for region in ("jp", "en", "cn", "tw", "kr"):
            for raw_cap in (140, 240):
                with self.subTest(region=region, raw_cap=raw_cap):
                    self.init_region(region)
                    data = wl3_rule_master_data()
                    data["eventSkillScoreUpLimits"] = json.dumps(
                        [{"id": 2, "eventId": 202, "scoreUpRateLimit": raw_cap}]
                    )
                    self.engine.update_masterdata_from_strings(data, region)
                    deck = self.recommend([1, 2, 3, 4, 5], 1, finale=False, event_id=202)
                    cap = raw_cap
                    self.assertEqual({card.skill_score_up for card in deck.cards}, {min(200, cap)})

    def test_wl3_power_cap_applies_to_chapters_and_finale_but_fixture_cap_is_finale_only(self):
        card_ids = [1, 2, 3, 4, 5]
        finale = self.recommend(card_ids, 1)
        normal = self.recommend(card_ids, 1, finale=False)

        self.assertEqual(finale.base_power, 450000)
        self.assertEqual(finale.fixture_bonus_power, 27000)
        self.assertEqual(finale.total_power, 336000)
        self.assertEqual(normal.fixture_bonus_power, 45000)
        self.assertEqual(normal.total_power, 336000)
        released_chapter = self.recommend(card_ids, 1, finale=False, event_id=202)
        self.assertEqual(released_chapter.total_power, 336000)
        wl2 = self.recommend(card_ids, 1, finale=False, event_id=163)
        self.assertGreater(wl2.total_power, 336000)

    def test_score_up_and_current_wl_honor_limits(self):
        card_ids = [1, 2, 3, 4, 5]
        current_honor = self.recommend(card_ids, 1, honor_ids=(301,))
        old_honor = self.recommend(card_ids, 1, honor_ids=(302,))
        normal = self.recommend(card_ids, 1, finale=False)

        self.assertEqual(current_honor.event_bonus_rate, 320)
        self.assertEqual(old_honor.event_bonus_rate, 270)
        self.assertEqual(max(card.event_bonus_rate for card in current_honor.cards), 110)
        self.assertEqual({card.skill_score_up for card in current_honor.cards}, {140})
        self.assertEqual({card.skill_score_up for card in normal.cards}, {200})

    def test_support_member_bonus_matches_leader_and_current_wl(self):
        options = binding.DeckRecommendOptions.from_dict(
            {
                "region": "jp",
                "user_data_str": wl3_test_user_data([201, 202, 203], fixture_rate=0),
                "world_bloom_finale_turn": 3,
                "forcedLeaderCharacterId": 1,
            }
        )
        bonuses = {
            card.card_id: card.bonus
            for card in self.engine.get_world_bloom_support_cards(options)
        }
        self.assertEqual(bonuses, {201: 32, 202: 12, 203: 12})


# JP 7.0.0 gates: five unit gates with level rows up to 70, plus gate 6
# ("shuffle", unit "none") which has no level rows at all.
GATE_TEST_CARDS = {
    # card id: (character id, support unit)
    11: (1, "none"),   # light_sound
    12: (5, "none"),   # idol
    13: (9, "none"),   # street (user has no street gate)
    14: (21, "none"),  # virtual singer without support unit
    15: (22, "idol"),  # virtual singer supporting idol
}


def gate_master_data():
    data = wl3_rule_master_data()
    data["cards"] = json.dumps(
        [
            wl3_test_card(card_id, character_id, support_unit)
            for card_id, (character_id, support_unit) in GATE_TEST_CARDS.items()
        ]
    )
    gate_units = ("light_sound", "idol", "street", "theme_park", "school_refusal")
    gates = [
        {"id": gate_id, "unit": unit, "mysekaiGateType": "unit"}
        for gate_id, unit in enumerate(gate_units, start=1)
    ]
    gates.append({"id": 6, "unit": "none", "mysekaiGateType": "shuffle"})
    data["mysekaiGates"] = json.dumps(gates)
    data["mysekaiGateLevels"] = json.dumps(
        [
            {
                "id": gate_id * 1000 + level,
                "mysekaiGateId": gate_id,
                "level": level,
                "powerBonusRate": level / 10,
            }
            for gate_id in range(1, 6)
            for level in range(1, 71)
        ]
    )
    return data


def gate_user_data(user_gates):
    character_ids = sorted({character_id for character_id, _ in GATE_TEST_CARDS.values()})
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
                for card_id in GATE_TEST_CARDS
            ],
            "userCharacters": [
                {"characterId": character_id, "characterRank": 1}
                for character_id in character_ids
            ],
            "userDecks": [],
            "userHonors": [],
            "userMysekaiCanvases": [],
            "userMysekaiFixtureGameCharacterPerformanceBonuses": [],
            "userMysekaiGates": [
                {"mysekaiGateId": gate_id, "mysekaiGateLevel": level}
                for gate_id, level in user_gates
            ],
        }
    ).encode()


class MysekaiGateBonusTests(unittest.TestCase):
    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()
        self.engine.update_masterdata_from_strings(gate_master_data(), "jp")
        self.engine.update_musicmetas_from_string(
            json.dumps(
                [
                    {
                        "music_id": 1,
                        "difficulty": "expert",
                        "music_time": 100,
                        "event_rate": 100,
                        "base_score": 1,
                        "base_score_auto": 1,
                        "skill_score_solo": [0] * 6,
                        "skill_score_auto": [0] * 6,
                        "skill_score_multi": [0] * 6,
                        "fever_score": 0,
                        "fever_end_time": 0,
                        "tap_count": 100,
                    }
                ]
            ),
            "jp",
        )

    def gate_bonuses(self, user_gates):
        options = binding.DeckRecommendOptions.from_dict(
            {
                "region": "jp",
                "user_data_str": gate_user_data(user_gates),
                "live_type": "multi",
                "music_id": 1,
                "music_diff": "expert",
                "target": "power",
                "algorithm": "dfs",
                "limit": 1,
                "fixed_cards": list(GATE_TEST_CARDS),
            }
        )
        deck = self.engine.recommend(options).decks[0]
        bonuses = {card.card_id: card.total_power - card.base_power for card in deck.cards}
        self.assertEqual(deck.gate_bonus_power, sum(bonuses.values()))
        return bonuses

    def test_shuffle_gate_without_levels_does_not_break_calculation(self):
        # Base power is 90000 per card; level 70 = 7%, level 40 = 4%.
        bonuses = self.gate_bonuses([(1, 70), (2, 40), (6, 1)])
        self.assertEqual(
            bonuses,
            {
                11: 6300,  # own unit gate, level 70
                12: 3600,  # own unit gate, level 40
                13: 0,  # no street gate
                14: 6300,  # highest-level gate (gate 1)
                15: 3600,  # support unit gate only
            },
        )

    def test_virtual_singer_uses_highest_level_gate_even_without_level_rows(self):
        # The client orders userMysekaiGates by level and takes the first; a
        # gate without a level row then yields 0 instead of falling back.
        bonuses = self.gate_bonuses([(1, 70), (2, 40), (6, 71)])
        self.assertEqual(bonuses[14], 0)
        self.assertEqual(bonuses[11], 6300)
        self.assertEqual(bonuses[15], 3600)

    def test_virtual_singer_ties_keep_user_data_order(self):
        self.assertEqual(self.gate_bonuses([(6, 40), (2, 40)])[14], 0)
        self.assertEqual(self.gate_bonuses([(2, 40), (6, 40)])[14], 3600)

    def test_unknown_gate_or_level_contributes_zero(self):
        bonuses = self.gate_bonuses([(99, 1), (1, 999)])
        self.assertEqual(set(bonuses.values()), {0})

# Marathon event whose bonus characters (1, 5, 9, 13, 17) fill a same-attribute
# deck on their own, so the card priority pre-filter drops every other card.
PINNED_EVENT_ID = 300
PINNED_BONUS_CHARACTERS = (1, 5, 9, 13, 17)


def pinned_marathon_master_data():
    data = wl3_rule_master_data()
    data.update(
        {
            "events": json.dumps([{"id": PINNED_EVENT_ID, "eventType": "marathon"}]),
            "eventCards": json.dumps(
                [
                    {
                        "id": card_id,
                        "eventId": PINNED_EVENT_ID,
                        "cardId": card_id,
                        "bonusRate": 20,
                        "leaderBonusRate": 0,
                    }
                    for card_id in range(1, 6)
                ]
            ),
            "eventDeckBonuses": json.dumps(
                [
                    {
                        "id": index,
                        "eventId": PINNED_EVENT_ID,
                        "gameCharacterUnitId": character_id,
                        "cardAttr": "cute",
                        "bonusRate": 50,
                    }
                    for index, character_id in enumerate(PINNED_BONUS_CHARACTERS, 1)
                ]
            ),
        }
    )
    return data


class MemoryEventTests(unittest.TestCase):
    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()
        data = wl3_rule_master_data()
        # All five attributes, including a virtual singer associated with VBS.
        cards = json.loads(data["cards"])
        for index, card in enumerate(cards):
            card["attr"] = ("cute", "cool", "pure", "happy", "mysterious")[index % 5]
            if card["id"] == 8:
                card["supportUnit"] = "street"
        data["cards"] = json.dumps(cards)
        units = json.loads(data["gameCharacterUnits"])
        units.append({"id": 102, "gameCharacterId": 21, "unit": "street"})
        data["gameCharacterUnits"] = json.dumps(units)
        self.master_data = data
        self.engine.update_masterdata_from_strings(data, "jp")
        self.engine.update_musicmetas_from_string(json.dumps([{
            "music_id": 1, "difficulty": "expert", "music_time": 100,
            "event_rate": 100, "base_score": 1, "base_score_auto": 1,
            "skill_score_solo": [0] * 6, "skill_score_auto": [0] * 6,
            "skill_score_multi": [0] * 6, "fever_score": 0,
            "fever_end_time": 0, "tap_count": 100,
        }]), "jp")

    def options(self, unit, cards):
        return {
            "region": "jp", "user_data_str": wl3_test_user_data(cards),
            "live_type": "multi", "music_id": 1, "music_diff": "expert",
            "event_me_unit": unit, "target": "power", "algorithm": "dfs",
            "limit": 1, "fixed_cards": cards,
        }

    def test_all_units_preserve_master_rank_and_exclude_associated_singers(self):
        for unit in ("light_sound", "idol", "street", "theme_park", "school_refusal", "piapro"):
            for cards in ([1, 2, 3, 4, 5], [1, 2, 3, 4, 8], [6, 7, 3, 5, 8]):
                with self.subTest(unit=unit, cards=cards):
                    options = binding.DeckRecommendOptions.from_dict(self.options(unit, cards))
                    self.assertEqual(options.to_dict()["event_me_unit"], unit)
                    deck = self.engine.recommend(options).decks[0]
                    expected = {
                        card_id: (75 if wl3_test_unit(WL3_TEST_CARD_CHARACTERS[card_id]) == unit else 25) + 10
                        for card_id in cards
                    }
                    self.assertEqual({card.card_id: card.event_bonus_rate for card in deck.cards}, expected)
                    self.assertEqual(deck.event_bonus_rate, sum(expected.values()))

    def test_mysekai_memory_event_preserves_unit_bonuses(self):
        cards = [1, 2, 3, 4, 8]
        for unit in ("light_sound", "idol", "street", "theme_park", "school_refusal", "piapro"):
            with self.subTest(unit=unit):
                options = self.options(unit, cards) | {"live_type": "mysekai"}
                deck = self.engine.recommend(binding.DeckRecommendOptions.from_dict(options)).decks[0]
                expected = {
                    card_id: (75 if wl3_test_unit(WL3_TEST_CARD_CHARACTERS[card_id]) == unit else 25) + 10
                    for card_id in cards
                }
                self.assertEqual({card.card_id: card.event_bonus_rate for card in deck.cards}, expected)
                self.assertEqual(deck.event_bonus_rate, sum(expected.values()))
                power_bonus = math.floor((1 + deck.total_power / 450000) * 10 + 1e-6) / 10
                expected_points = math.floor(power_bonus * (1 + sum(expected.values()) / 100) + 1e-6) * 500
                self.assertEqual(deck.mysekai_event_point, expected_points)

    def test_memory_event_bonus_changes_selection_and_event_points(self):
        options = self.options("street", list(range(1, 9)))
        options.pop("fixed_cards")
        options["target"] = "score"
        deck = self.engine.recommend(binding.DeckRecommendOptions.from_dict(options)).decks[0]
        self.assertIn(3, [card.card_id for card in deck.cards])  # Kohane, the only VBS human in this pool.
        self.assertEqual(deck.event_bonus_rate, 225)
        base = 110 + deck.live_score // 17000 + min(16, (4 * deck.live_score) // 340000)
        self.assertEqual(deck.score, int(base * 3.25))

    def test_multi_teammate_term_follows_event_score_ceiling(self):
        # configs.event_score_ceiling caps the teammate score sum: JP 5,500,000 -> 16, EN 4,500,000 -> 13.
        # Without configs the engine falls back to the JP value.
        for ceiling, cap in ((None, 16), (5500000, 16), (4500000, 13)):
            with self.subTest(ceiling=ceiling):
                data = dict(self.master_data)
                if ceiling is not None:
                    data["configs"] = json.dumps([
                        {"configKey": "date_change_hour", "value": "4"},
                        {"configKey": "event_score_ceiling", "value": str(ceiling)},
                    ])
                self.engine.update_masterdata_from_strings(data, "jp")
                options = self.options("street", list(range(1, 9)))
                options.pop("fixed_cards")
                options["target"] = "score"
                deck = self.engine.recommend(binding.DeckRecommendOptions.from_dict(options)).decks[0]
                teammate_sum = 4 * deck.live_score
                self.assertGreater(teammate_sum // 340000, 16)  # make sure the cap is actually exercised
                base = 110 + deck.live_score // 17000 + cap
                self.assertEqual(deck.score, int(base * 3.25))

    def test_invalid_event_score_ceiling_is_reported(self):
        data = dict(self.master_data)
        data["configs"] = json.dumps([{"configKey": "event_score_ceiling", "value": "not-a-number"}])
        self.engine.update_masterdata_from_strings(data, "jp")
        options = self.options("street", list(range(1, 9)))
        options.pop("fixed_cards")
        options["target"] = "score"
        with self.assertRaisesRegex(Exception, "Invalid configs.event_score_ceiling value: not-a-number"):
            self.engine.recommend(binding.DeckRecommendOptions.from_dict(options))

    def test_rejects_mixed_selectors(self):
        for extra in (
            {"event_id": 202}, {"event_attr": "cute"}, {"event_unit": "idol"},
            {"world_bloom_event_turn": 1}, {"world_bloom_finale_turn": 3},
            {"world_bloom_character_id": 9}, {"event_type": "cheerful_carnival"},
            {"custom_bonus_attr": "cool"}, {"custom_bonus_character_ids": [9]},
            {"live_type": "challenge"},
        ):
            with self.subTest(extra=extra):
                options = self.options("street", [1, 2, 3, 4, 5]) | extra
                with self.assertRaisesRegex(ValueError, "event_me_unit requires"):
                    self.engine.recommend(binding.DeckRecommendOptions.from_dict(options))
        options = self.options("invalid", [1, 2, 3, 4, 5])
        with self.assertRaisesRegex(ValueError, "Invalid memory event unit"):
            self.engine.recommend(binding.DeckRecommendOptions.from_dict(options))


class RegionalBonusRoundingTests(unittest.TestCase):
    """TW/KR/CN round character rank and area item bonuses in integer basis points."""

    RATE = 1.15  # float32(1.15) * 0.01f * 30000 lands just under 345, which exposes the JP per-stat floor

    @staticmethod
    def f32(value):
        return struct.unpack("<f", struct.pack("<f", value))[0]

    def deck(self, region):
        data = wl3_rule_master_data()
        ranks = json.loads(data["characterRanks"])
        for rank in ranks:
            rank.update(power1BonusRate=self.RATE, power2BonusRate=self.RATE, power3BonusRate=self.RATE)
        data["characterRanks"] = json.dumps(ranks)
        engine = binding.SekaiDeckRecommend()
        engine.update_masterdata_from_strings(data, region)
        engine.update_musicmetas_from_string(json.dumps([{
            "music_id": 1, "difficulty": "expert", "music_time": 100,
            "event_rate": 100, "base_score": 1, "base_score_auto": 1,
            "skill_score_solo": [0] * 6, "skill_score_auto": [0] * 6,
            "skill_score_multi": [0] * 6, "fever_score": 0,
            "fever_end_time": 0, "tap_count": 100,
        }]), region)
        cards = [1, 2, 3, 4, 5]
        options = {
            "region": region, "user_data_str": wl3_test_user_data(cards),
            "live_type": "multi", "music_id": 1, "music_diff": "expert",
            "event_me_unit": "street", "target": "power", "algorithm": "dfs",
            "limit": 1, "fixed_cards": cards,
        }
        return engine.recommend(binding.DeckRecommendOptions.from_dict(options)).decks[0]

    def test_character_rank_bonus_rounding_per_region(self):
        stat = 30000
        f32 = self.f32
        jp_per_card = 3 * math.floor(f32(f32(f32(self.RATE) * f32(0.01)) * stat))
        cn_per_card = (3 * round(f32(f32(self.RATE) * 100.0)) * stat) // 10000
        self.assertNotEqual(jp_per_card, cn_per_card)
        self.assertEqual(self.deck("jp").character_bonus_power, 5 * jp_per_card)
        for region in ("tw", "kr", "cn"):
            with self.subTest(region=region):
                self.assertEqual(self.deck(region).character_bonus_power, 5 * cn_per_card)


class PinnedCharacterTests(unittest.TestCase):
    """Pinned characters must survive the dfs_ga card priority pre-filter."""

    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()
        self.engine.update_masterdata_from_strings(pinned_marathon_master_data(), "jp")
        self.engine.update_musicmetas_from_string(
            json.dumps(
                [
                    {
                        "music_id": 1,
                        "difficulty": "expert",
                        "music_time": 100,
                        "event_rate": 100,
                        "base_score": 1,
                        "base_score_auto": 1,
                        "skill_score_solo": [0.1] * 6,
                        "skill_score_auto": [0.1] * 6,
                        "skill_score_multi": [0.1] * 6,
                        "fever_score": 0,
                        "fever_end_time": 0,
                        "tap_count": 100,
                    }
                ]
            ),
            "jp",
        )

    def recommend(self, algorithm, fixed_characters, leader):
        options = binding.DeckRecommendOptions.from_dict(
            {
                "region": "jp",
                "user_data_str": wl3_test_user_data([1, 2, 3, 4, 5, 6, 7, 8]),
                "live_type": "multi",
                "music_id": 1,
                "music_diff": "expert",
                "event_id": PINNED_EVENT_ID,
                "target": "score",
                "algorithm": algorithm,
                "limit": 1,
                "timeout_ms": 2000,
                "fixed_characters": fixed_characters,
                "forcedLeaderCharacterId": leader,
            }
        )
        return self.engine.recommend(options).decks[0]

    def test_pinned_non_bonus_character_keeps_its_cards(self):
        # Character 2 (card 6) has no event bonus and is filtered out by the
        # priority tables; dfs_ga used to fail with "no cards to select".
        for algorithm in ("dfs_ga", "dfs", "ga", "xbb"):
            with self.subTest(algorithm=algorithm):
                deck = self.recommend(algorithm, [1, 2], 1)
                characters = [WL3_TEST_CARD_CHARACTERS[card.card_id] for card in deck.cards]
                self.assertEqual(characters[0], 1)
                self.assertIn(2, characters)

    def test_pinned_character_without_cards_is_rejected(self):
        # Character 3 has no owned card at all.
        for algorithm in ("dfs_ga", "dfs", "xbb"):
            with self.subTest(algorithm=algorithm):
                with self.assertRaisesRegex(ValueError, "Fixed character 3 has no usable card"):
                    self.recommend(algorithm, [1, 3], 1)


def bloom_festival_master_data():
    """Marathon fixture where card 1 is an untrained Bloom Festival card (absorb skill only)."""
    data = pinned_marathon_master_data()
    cards = json.loads(data["cards"])
    for card in cards:
        if card["id"] == 1:
            card["skillId"] = 2
            card["specialTrainingSkillId"] = 3
    skills = json.loads(data["skills"])
    skills.append(
        {
            "id": 2,
            "skillEffects": [
                {
                    "id": 2,
                    "skillEffectType": "score_up",
                    "skillEffectDetails": [{"id": 2, "level": 1, "activateEffectValue": 80}],
                },
                {
                    "id": 3,
                    "skillEffectType": "other_member_score_up_reference_rate",
                    "skillEffectDetails": [
                        {"id": 3, "level": 1, "activateEffectValue": 50, "activateEffectValue2": 70}
                    ],
                },
            ],
        }
    )
    skills.append(
        {
            "id": 3,
            "skillEffects": [
                {
                    "id": 4,
                    "skillEffectType": "score_up",
                    "skillEffectDetails": [{"id": 4, "level": 1, "activateEffectValue": 120}],
                }
            ],
        }
    )
    data["cards"] = json.dumps(cards)
    data["skills"] = json.dumps(skills)
    return data


def target_key(deck, target):
    if target == "power":
        return (deck.total_power, deck.score)
    if target == "skill":
        return (round(deck.multi_live_score_up, 9), deck.live_score)
    if target == "bonus":
        return (round(deck.event_bonus_rate + deck.support_deck_bonus_rate, 9), deck.score)
    return (deck.score, deck.live_score)


class BloomFestivalAndXbbTests(unittest.TestCase):
    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()
        self.engine.update_masterdata_from_strings(bloom_festival_master_data(), "jp")
        self.engine.update_musicmetas_from_string(
            json.dumps(
                [
                    {
                        "music_id": 1,
                        "difficulty": "expert",
                        "music_time": 100,
                        "event_rate": 100,
                        "base_score": 1,
                        "base_score_auto": 1,
                        "skill_score_solo": [0.1] * 6,
                        "skill_score_auto": [0.1] * 6,
                        "skill_score_multi": [0.1] * 6,
                        "fever_score": 0,
                        "fever_end_time": 0,
                        "tap_count": 100,
                    }
                ]
            ),
            "jp",
        )

    def recommend(self, algorithm, **extra):
        options = {
            "region": "jp",
            "user_data_str": wl3_test_user_data([1, 2, 3, 4, 5, 6, 7, 8]),
            "live_type": "multi",
            "music_id": 1,
            "music_diff": "expert",
            "event_id": PINNED_EVENT_ID,
            "target": "score",
            "algorithm": algorithm,
            "limit": 3,
            "timeout_ms": 2000,
        }
        options.update(extra)
        return self.engine.recommend(binding.DeckRecommendOptions.from_dict(options)).decks

    def test_untrained_bloom_festival_card_absorbs(self):
        # Card 1 only has its absorb skill: 80% + min(floor(200 * 50%), 70) = 150%.
        for algorithm in ("dfs", "xbb"):
            with self.subTest(algorithm=algorithm):
                deck = self.recommend(algorithm, fixed_cards=[1], limit=1)[0]
                card = next(card for card in deck.cards if card.card_id == 1)
                self.assertEqual(card.skill_score_up, 150)

    def test_xbb_matches_exhaustive_dfs(self):
        for target in ("score", "skill", "power", "bonus"):
            for live_type in ("multi", "solo"):
                with self.subTest(target=target, live_type=live_type):
                    dfs = self.recommend("dfs", target=target, live_type=live_type)
                    xbb = self.recommend("xbb", target=target, live_type=live_type)
                    self.assertEqual([target_key(deck, target) for deck in xbb], [target_key(deck, target) for deck in dfs])


class XbbWorldBloomTests(unittest.TestCase):
    """XBB must return the same top decks as exhaustive dfs on World Link chapters and finales."""

    CARDS = [1, 2, 3, 4, 5, 6, 7, 8, 201, 202, 203]

    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()
        self.engine.update_masterdata_from_strings(wl3_rule_master_data(), "jp")
        self.engine.update_musicmetas_from_string(
            json.dumps(
                [
                    {
                        "music_id": 1,
                        "difficulty": "expert",
                        "music_time": 100,
                        "event_rate": 100,
                        "base_score": 1,
                        "base_score_auto": 1,
                        "skill_score_solo": [0.1, 0.12, 0.08, 0.1, 0.11, 0.2],
                        "skill_score_auto": [0.1] * 6,
                        "skill_score_multi": [0.1] * 6,
                        "fever_score": 0,
                        "fever_end_time": 0,
                        "tap_count": 100,
                    }
                ]
            ),
            "jp",
        )

    def recommend(self, algorithm, target, extra):
        options = {
            "region": "jp",
            "user_data_str": wl3_test_user_data(self.CARDS),
            "live_type": "multi",
            "music_id": 1,
            "music_diff": "expert",
            "target": target,
            "algorithm": algorithm,
            "limit": 3,
            "timeout_ms": 20000,
        }
        options.update(extra)
        return self.engine.recommend(binding.DeckRecommendOptions.from_dict(options)).decks

    def top(self, algorithm, target, extra):
        return sorted(target_key(deck, target) for deck in self.recommend(algorithm, target, extra))

    def decks(self, algorithm, target, extra):
        # In result order, with each deck's cards in order: the first card is the leader.
        found = self.recommend(algorithm, target, extra)
        return [(target_key(deck, target), [card.card_id for card in deck.cards]) for deck in found]

    def test_power_limit_only_applies_to_third_turn(self):
        for event_id in (163, 202):
            with self.subTest(event_id=event_id):
                extra = {"event_id": event_id, "world_bloom_character_id": 1, "limit": 8}
                top = self.top("xbb", "power", extra)
                self.assertEqual(top, self.top("dfs", "power", extra))
                self.assertEqual(len(top), 8)
                for power, _ in top:
                    if event_id == 202:
                        self.assertEqual(power, 336000)
                    else:
                        self.assertGreater(power, 336000)

    def test_finale_leader_can_share_a_fixed_slot(self):
        for target in ("score", "bonus", "power", "skill"):
            with self.subTest(target=target):
                extra = {"world_bloom_finale_turn": 3, "fixed_cards": [1], "fixed_characters": [1, 5, 9]}
                self.assertEqual(self.top("xbb", target, extra), self.top("dfs", target, extra))

    def test_finale_first_fixed_character_leads(self):
        # Without a forced leader, the first fixed character leads a finale deck, as it does
        # in dfs and ga. v0.6.1 let xbb pick whichever leader scored best instead, and v0.6.0
        # crashed on the five-character cases by placing an outside leader as a sixth card.
        for target in ("score", "bonus", "power", "skill"):
            for required in ([1, 5], [5, 1], [9, 1, 5], [1, 2, 5, 6, 9], [9, 6, 5, 2, 1]):
                with self.subTest(target=target, required=required):
                    extra = {"world_bloom_finale_turn": 3, "fixed_characters": required}
                    decks = self.decks("xbb", target, extra)
                    self.assertTrue(decks)
                    for _, card_ids in decks:
                        self.assertEqual(WL3_TEST_CARD_CHARACTERS[card_ids[0]], required[0])
                    forced = dict(extra, forcedLeaderCharacterId=required[0])
                    self.assertEqual(decks, self.decks("xbb", target, forced))
                    for algorithm in ("dfs", "ga"):
                        self.assertEqual(self.top("xbb", target, extra), self.top(algorithm, target, extra))

    def test_finale_free_leader_with_every_slot_fixed(self):
        # Five fixed cards fill the deck, so only their own characters can lead it.
        cards = [1, 2, 3, 6, 7]
        for target in ("score", "bonus", "power", "skill"):
            with self.subTest(target=target):
                extra = {"world_bloom_finale_turn": 3, "fixed_cards": cards, "limit": 50}
                free = self.top("xbb", target, extra)
                forced = []
                for card_id in cards:
                    leader = WL3_TEST_CARD_CHARACTERS[card_id]
                    forced += self.top("xbb", target, dict(extra, forcedLeaderCharacterId=leader))
                self.assertTrue(free)
                self.assertEqual(free, sorted(forced))

    def test_xbb_matches_dfs_on_world_link(self):
        events = {
            "chapter": {"event_id": 202, "world_bloom_character_id": 1},
            "finale-forced": {"world_bloom_finale_turn": 3, "forcedLeaderCharacterId": 5},
            "finale-free": {"world_bloom_finale_turn": 3},
        }
        variants = {
            "default": {},
            "solo": {"live_type": "solo"},
            "max-order": {"live_type": "solo", "skill_order_choose_strategy": "max"},
            "min-order": {"live_type": "solo", "skill_order_choose_strategy": "min"},
            "specific-order": {
                "live_type": "solo",
                "skill_order_choose_strategy": "specific",
                "specific_skill_order": [4, 3, 2, 1, 0],
            },
            "keep-state": {"keep_after_training_state": True},
            "member3": {"member": 3},
        }
        for event_name, event in events.items():
            for target in ("score", "power", "bonus", "skill"):
                for variant_name, variant in variants.items():
                    extra = {**event, **variant}
                    with self.subTest(event=event_name, target=target, variant=variant_name):
                        self.assertEqual(self.top("xbb", target, extra), self.top("dfs", target, extra))


if __name__ == "__main__":
    unittest.main()
