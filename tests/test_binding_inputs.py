"""Binding input robustness: unloaded state, atomic updates, numeric limits, size caps.

Every invalid input must surface as a Python exception (never a crash), and a
failed update_* / load_* must leave the previously loaded data usable.
"""

import json
import math
import os
import tempfile
import unittest
from pathlib import Path

from test_binding_smoke import binding, wl3_rule_master_data, wl3_test_user_data


MIB = 1 << 20
MAX_USER_DATA_BYTES = 256 * MIB
MAX_MASTER_DATA_FILE_BYTES = 512 * MIB
MAX_MUSIC_METAS_BYTES = 256 * MIB
MAX_RECOMMEND_LIMIT = 10000
MAX_GA_POP_SIZE = 1000000

CARDS = [1, 2, 3, 4, 5, 6, 7, 8]
MUSIC_META = {
    "music_id": 1, "difficulty": "expert", "music_time": 100,
    "event_rate": 100, "base_score": 1, "base_score_auto": 1,
    "skill_score_solo": [0.1] * 6, "skill_score_auto": [0.1] * 6,
    "skill_score_multi": [0.1] * 6, "fever_score": 0,
    "fever_end_time": 0, "tap_count": 100,
}


def sparse_file(path, size):
    # 稀疏文件：file_size很大但不占磁盘，用于验证读文件前的大小检查
    with open(path, "wb") as f:
        f.truncate(size)


class BindingInputTests(unittest.TestCase):
    def setUp(self):
        self.engine = binding.SekaiDeckRecommend()
        self.master_data = wl3_rule_master_data()
        self.engine.update_masterdata_from_strings(self.master_data, "jp")
        self.engine.update_musicmetas_from_string(json.dumps([MUSIC_META]), "jp")
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def options(self, **extra):
        data = {
            "region": "jp", "user_data_str": wl3_test_user_data(CARDS),
            "live_type": "multi", "music_id": 1, "music_diff": "expert",
            "limit": 1, "algorithm": "dfs",
        }
        data.update(extra)
        # 值为None表示不传该字段
        return binding.DeckRecommendOptions.from_dict({k: v for k, v in data.items() if v is not None})

    def recommend(self, **extra):
        return self.engine.recommend(self.options(**extra))

    def assert_still_works(self):
        self.assertEqual(len(self.recommend().decks), 1)

    # --- issue 5: unloaded DeckRecommendUserData ---------------------------

    def unloaded_options(self):
        options = self.options()
        options.user_data_str = None
        options.user_data = binding.DeckRecommendUserData()
        options.event_id = None
        return options

    def test_unloaded_user_data_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "user_data has not been loaded"):
            self.engine.recommend(self.unloaded_options())

    def test_unloaded_user_data_is_rejected_in_batch(self):
        with self.assertRaisesRegex(ValueError, "batch item 0: user_data has not been loaded"):
            self.engine.recommend_batch([self.unloaded_options()])

    def test_unloaded_user_data_is_rejected_by_other_entries(self):
        options = self.unloaded_options()
        options.world_bloom_event_turn = 1
        options.event_unit = "light_sound"
        options.world_bloom_character_id = 1
        with self.assertRaisesRegex(ValueError, "user_data has not been loaded"):
            self.engine.get_world_bloom_support_cards(options)
        with self.assertRaisesRegex(ValueError, "user_data has not been loaded"):
            self.engine.recommend_area_items(self.unloaded_options(), [1])

    def test_failed_user_data_load_keeps_previous_data(self):
        user_data = binding.DeckRecommendUserData()
        user_data.load_from_bytes(wl3_test_user_data(CARDS))
        with self.assertRaises(RuntimeError):
            user_data.load_from_bytes(b"{")
        with self.assertRaises(RuntimeError):
            user_data.load_from_file(os.path.join(self.tmp.name, "missing.json"))
        options = self.options()
        options.user_data_str = None
        options.user_data = user_data
        self.assertEqual(len(self.engine.recommend(options).decks), 1)

    # --- issue 6: update_* is all-or-nothing --------------------------------

    def test_failed_masterdata_update_keeps_previous_region_data(self):
        broken = dict(self.master_data, cards="[{]")
        with self.assertRaisesRegex(RuntimeError, "cards"):
            self.engine.update_masterdata_from_strings(broken, "jp")
        self.assert_still_works()
        missing_dir = os.path.join(self.tmp.name, "no-such-dir")
        with self.assertRaises(Exception):
            self.engine.update_masterdata(missing_dir, "jp")
        self.assert_still_works()

    def test_failed_musicmetas_update_keeps_previous_region_data(self):
        with self.assertRaisesRegex(RuntimeError, "music metas"):
            self.engine.update_musicmetas_from_string("[{]", "jp")
        self.assert_still_works()
        with self.assertRaisesRegex(RuntimeError, "music metas"):
            self.engine.update_musicmetas(os.path.join(self.tmp.name, "missing.json"), "jp")
        self.assert_still_works()
        # 不完整的条目只被跳过，不算更新失败
        short_meta = dict(MUSIC_META, music_id=999, skill_score_solo=[0.1] * 5)
        self.engine.update_musicmetas_from_string(json.dumps([short_meta, MUSIC_META]), "jp")
        self.assert_still_works()

    # --- issue 7 (binding side) and other numeric options --------------------

    def test_numeric_option_limits(self):
        cases = {
            "limit 0": {"limit": 0},
            "limit too large": {"limit": MAX_RECOMMEND_LIMIT + 1},
            "member 1": {"member": 1},
            "member 6": {"member": 6},
            "timeout": {"timeout_ms": -1},
            "ga parent 0": {"algorithm": "ga", "ga_options": {"parent_size": 0}},
            "ga parent > pop": {"algorithm": "ga", "ga_options": {"pop_size": 10, "parent_size": 11}},
            "ga pop 0": {"algorithm": "ga", "ga_options": {"pop_size": 0}},
            "ga pop too large": {"algorithm": "ga", "ga_options": {"pop_size": MAX_GA_POP_SIZE + 1}},
            "ga elite": {"algorithm": "ga", "ga_options": {"elite_size": -1}},
            "ga max iter": {"algorithm": "ga", "ga_options": {"max_iter": 0}},
            "ga crossover nan": {"algorithm": "ga", "ga_options": {"crossover_rate": math.nan}},
            "ga mutation inf": {"algorithm": "ga", "ga_options": {"base_mutation_rate": math.inf}},
            "ga no improve rate nan": {"algorithm": "ga", "ga_options": {"no_improve_iter_to_mutation_rate": math.nan}},
            "sa cooling nan": {"algorithm": "sa", "sa_options": {"cooling_rate": math.nan}},
            "sa run 0": {"algorithm": "sa", "sa_options": {"run_num": 0}},
            "score up lower bound nan": {"multi_live_score_up_lower_bound": math.nan},
            "teammate score up": {"multi_live_teammate_score_up": 1001},
            "teammate power": {"multi_live_teammate_power": -1},
            "bonus overflow": {"target": "bonus", "target_bonus_list": [2**31 - 1]},
            "bonus negative": {"target": "bonus", "target_bonus_list": [-2]},
            "challenge character": {"live_type": "challenge", "challenge_live_character_id": 27},
            "fixed character": {"fixed_characters": [0]},
            "forced leader": {"forcedLeaderCharacterId": 27},
            "specific order": {"skill_order_choose_strategy": "specific", "specific_skill_order": [0, 1, 2, 3, 5]},
            "wl turn": {"world_bloom_event_turn": 4},
        }
        for name, extra in cases.items():
            with self.subTest(name):
                with self.assertRaises(ValueError):
                    self.recommend(**extra)
        # 边界内的值照常可用
        self.assertGreater(len(self.recommend(limit=MAX_RECOMMEND_LIMIT).decks), 1)
        self.assertEqual(
            len(self.recommend(algorithm="ga", ga_options={"seed": 1, "pop_size": 50, "parent_size": 1}).decks),
            1,
        )

    def test_music_recommend_deck_validation(self):
        options = self.options()
        deck = self.recommend().decks[0]
        self.assertTrue(self.engine.recommend_music(options, deck))

        def mutated(**changes):
            copy = binding.RecommendDeck.from_dict(deck.to_dict())
            for key, value in changes.items():
                setattr(copy, key, value)
            return copy

        with self.assertRaisesRegex(ValueError, "1-5 cards"):
            self.engine.recommend_music(options, mutated(cards=[]))
        with self.assertRaisesRegex(ValueError, "1-5 cards"):
            self.engine.recommend_music(options, mutated(cards=list(deck.cards) * 2))
        with self.assertRaisesRegex(ValueError, "total_power"):
            self.engine.recommend_music(options, mutated(total_power=2**31 - 1))
        with self.assertRaisesRegex(ValueError, "event_bonus_rate"):
            self.engine.recommend_music(options, mutated(event_bonus_rate=math.nan))
        card = binding.RecommendCard.from_dict(deck.cards[0].to_dict())
        card.skill_score_up = -1
        with self.assertRaisesRegex(ValueError, "skill_score_up"):
            self.engine.recommend_music(options, mutated(cards=[card]))
        # 未知default_image不再写入全局枚举表，也不影响计算
        card = binding.RecommendCard.from_dict(deck.cards[0].to_dict())
        card.default_image = "not-a-real-image-state"
        self.assertTrue(self.engine.recommend_music(options, mutated(cards=[card])))
        options.multi_live_teammate_power = 10**8
        with self.assertRaisesRegex(ValueError, "teammate power"):
            self.engine.recommend_music(options, deck)

    def test_exact_live_power_limits(self):
        for power in (0, -5, 2**31 - 1):
            with self.subTest(power=power):
                with self.assertRaises(ValueError):
                    self.engine.calculate_exact_live("jp", power, [], "multi", "{}")
        with self.assertRaisesRegex(ValueError, "skill"):
            self.engine.calculate_exact_live("jp", 1000, [math.nan], "multi", "{}")

    # --- issue 15: size caps --------------------------------------------------

    def test_oversized_files_are_rejected_before_reading(self):
        user_file = os.path.join(self.tmp.name, "user.json")
        sparse_file(user_file, MAX_USER_DATA_BYTES + 1)
        user_data = binding.DeckRecommendUserData()
        with self.assertRaisesRegex(ValueError, "too large"):
            user_data.load_from_file(user_file)
        with self.assertRaisesRegex(ValueError, "too large"):
            self.recommend(user_data_str=None, user_data_file_path=user_file)

        metas_file = os.path.join(self.tmp.name, "metas.json")
        sparse_file(metas_file, MAX_MUSIC_METAS_BYTES + 1)
        with self.assertRaisesRegex(ValueError, "too large"):
            self.engine.update_musicmetas(metas_file, "jp")

        master_dir = Path(self.tmp.name, "master")
        master_dir.mkdir()
        for key, value in self.master_data.items():
            (master_dir / f"{key}.json").write_text(value)
        self.engine.update_masterdata(str(master_dir), "jp")
        sparse_file(master_dir / "cards.json", MAX_MASTER_DATA_FILE_BYTES + 1)
        with self.assertRaisesRegex(ValueError, "too large"):
            self.engine.update_masterdata(str(master_dir), "jp")
        self.assert_still_works()

    def test_oversized_user_data_bytes_are_rejected(self):
        user_data = binding.DeckRecommendUserData()
        with self.assertRaisesRegex(ValueError, "too large"):
            user_data.load_from_bytes(b" " * (MAX_USER_DATA_BYTES + 1))


if __name__ == "__main__":
    unittest.main()
