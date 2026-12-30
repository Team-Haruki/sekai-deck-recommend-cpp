"""calculate_exact_live against the game's scoring rules, on synthetic charts."""

import json
import math
import struct
import unittest

from test_binding_smoke import binding, wl3_rule_master_data


NORMAL, FLICK_CRITICAL, TICK = 1, 8, 9
WEIGHTS = {NORMAL: 10.0, FLICK_CRITICAL: 30.0, TICK: 1.0}
POWER = 300000


def f32(value):
    return struct.unpack("<f", struct.pack("<f", value))[0]


def combo_coefficient(combo):
    return f32(1.0 + (combo - 1) // 100 * 0.01)


def chart(times, types=None, skills=(), fevers=()):
    types = types or [NORMAL] * len(times)
    return json.dumps({
        "notes": [{"time": time, "type": note_type} for time, note_type in zip(times, types, strict=True)],
        "skills": [{"time": time} for time in skills],
        "fevers": [{"time": time} for time in fevers],
    })


class ExactLiveTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.engine = binding.SekaiDeckRecommend()
        data = wl3_rule_master_data()
        data["ingameNotes"] = json.dumps([
            {"id": NORMAL, "ingameNoteType": "normal", "scoreCoefficient": 10.0},
            {"id": FLICK_CRITICAL, "ingameNoteType": "flick_critical", "scoreCoefficient": 30.0},
            {"id": TICK, "ingameNoteType": "long_combo_auto", "scoreCoefficient": 1.0},
        ])
        data["ingameCombos"] = json.dumps([
            {"id": tier + 1, "fromCount": tier * 100 + 1, "toCount": tier * 100 + 100,
             "scoreCoefficient": combo_coefficient(tier * 100 + 1)}
            for tier in range(10)
        ])
        cls.engine.update_masterdata_from_strings(data, "jp")

    def calculate(self, score, skills=(), live_type="solo", power=POWER, **extra):
        return self.engine.calculate_exact_live("jp", power, list(skills), live_type, score, **extra)

    def scores(self, *args, **extra):
        return [note["score"] for note in self.calculate(*args, **extra)["notes"]]

    def test_plain_chart(self):
        detail = self.calculate(chart(range(20)))
        self.assertEqual([note["score"] for note in detail["notes"]], [60000.0] * 20)
        self.assertEqual(detail["total"], 1200000.0)
        self.assertEqual(detail["active_bonus"], 0.0)

    def test_note_score_is_at_least_one(self):
        self.assertEqual(self.calculate(chart(range(20)), power=1)["total"], 20.0)

    def test_skill_is_added_to_the_base_rate(self):
        score = chart(range(20), skills=[0])
        self.assertEqual(self.scores(score, [100])[:6], [120000.0] * 5 + [60000.0])
        self.assertEqual(self.scores(score, [120])[:6], [132000.0] * 5 + [60000.0])
        self.assertEqual(self.scores(score, [0])[:6], [60000.0] * 6)

    def test_skill_beyond_float32_range_is_rejected(self):
        for skill in (1e38, 1e300):
            with self.subTest(skill=skill):
                with self.assertRaisesRegex(ValueError, "skills are too large"):
                    self.calculate(chart(range(20), skills=[0]), [skill])

    def test_overlapping_skills_add_up(self):
        detail = self.calculate(chart(range(20), skills=[0, 3]), [100, 120])
        self.assertEqual(
            [note["effect_bonuses"] for note in detail["notes"][:9]],
            [[100.0]] * 3 + [[100.0, 120.0]] * 2 + [[120.0]] * 3 + [[]],
        )
        self.assertEqual(
            [note["score"] for note in detail["notes"][:9]],
            [120000.0] * 3 + [192000.0] * 2 + [132000.0] * 3 + [60000.0],
        )

    def test_skill_window_excludes_its_end(self):
        times = [1.9, 2.0, 6.9, 7.0]
        detail = self.calculate(chart(times, skills=[2.0]), [100])
        self.assertEqual([len(note["effect_bonuses"]) for note in detail["notes"]], [0, 1, 1, 0])

    def test_skill_window_edges_tolerate_time_rounding(self):
        # Chart times are computed, so a note on an edge can come out just before it.
        times = [math.nextafter(2.0, 0.0), math.nextafter(7.0, 0.0)]
        detail = self.calculate(chart(times, skills=[2.0]), [100])
        self.assertEqual([len(note["effect_bonuses"]) for note in detail["notes"]], [1, 0])

    def test_combo_tick_uses_the_combo_before_it(self):
        times = [index / 10 for index in range(102)]

        def coefficients(tick_position):
            types = [NORMAL] * len(times)
            types[tick_position - 1] = TICK
            return [note["combo_coefficient"] for note in self.calculate(chart(times, types))["notes"]]

        self.assertEqual(coefficients(101)[99:], [combo_coefficient(100)] * 2 + [combo_coefficient(101)])
        self.assertEqual(coefficients(102)[99:], [combo_coefficient(100)] + [combo_coefficient(101)] * 2)
        self.assertEqual(coefficients(1)[0], combo_coefficient(1))

    def test_fever_multiplies_the_finished_note_score(self):
        # 40 notes: the window ends at the 4th note from the Fever start, which is outside it.
        score = chart(range(40), skills=[10], fevers=[5, 10])
        detail = self.calculate(score, [100], "multi")
        notes = detail["notes"]
        self.assertEqual([note["score"] for note in notes[9:16]],
                         [30000.0] + [90000.0] * 3 + [60000.0] * 2 + [30000.0])
        self.assertEqual(notes[10]["effect_bonuses"], [100.0, 50.0])
        self.assertEqual(notes[13]["effect_bonuses"], [100.0])
        self.assertEqual(self.scores(score, [100], "solo")[10], 60000.0)

    def test_fever_window_of_short_charts_and_missing_fever(self):
        # Fewer than 20 notes: the window ends at the first note from the Fever start.
        self.assertEqual(self.scores(chart(range(10), fevers=[2, 5]), live_type="multi"), [120000.0] * 10)
        self.assertEqual(self.scores(chart(range(10), fevers=[2, 50]), live_type="multi"), [120000.0] * 10)
        self.assertEqual(self.scores(chart(range(10)), live_type="multi"), [120000.0] * 10)

    def test_fever_chart_overrides_the_window(self):
        scores = self.scores(
            chart(range(40), fevers=[5, 10]), live_type="multi",
            fever_music_score_json=chart(range(40), fevers=[15, 20]),
        )
        self.assertEqual([index for index, score in enumerate(scores) if score == 45000.0], [20, 21, 22])

    def test_play_level_scales_the_base_score(self):
        score = chart(range(20))
        self.assertEqual(self.calculate(score, play_level=30)["total"], 1350000.0)
        self.assertEqual(self.calculate(score, play_level=5), self.calculate(score))
        self.assertEqual(self.calculate(score, play_level=None), self.calculate(score))
        for play_level in (0, 101, -1):
            with self.subTest(play_level=play_level):
                with self.assertRaisesRegex(ValueError, "play_level"):
                    self.calculate(score, play_level=play_level)
        with self.assertRaises(TypeError):
            self.calculate(score, play_level=30.5)

    def test_praise_is_floored_per_event(self):
        score = chart(range(20))
        for live_type in ("multi", "cheerful"):
            with self.subTest(live_type=live_type):
                # 0.015 * 1234567 = 18518.505
                detail = self.calculate(score, live_type=live_type, multi_sum_power=1234567)
                self.assertEqual(detail["active_bonus"], 5 * 18518.0)
                self.assertEqual(detail["total"], 1200000.0 + 5 * 18518.0)
        self.assertEqual(self.calculate(score, live_type="multi")["active_bonus"], 5 * 22500.0)

    def test_float32_rounding_matches_the_game_formula(self):
        count, power, play_level = 950, 307895, 31
        times = [index * 0.11 for index in range(count)]
        types = [(NORMAL, TICK, FLICK_CRITICAL, TICK, NORMAL, NORMAL, TICK)[index % 7] for index in range(count)]
        skill_times, skills = [9.9, 12.0, 60.0], [133.7, 108.4, 159.9]

        level = f32(f32((play_level - 5) * f32(0.005)) + 1.0)
        base_total = math.floor(f32(level * f32(4 * power)))
        base_note = f32(base_total / f32(sum(WEIGHTS[note_type] for note_type in types)))
        expected, total = [], 0.0
        for index, (time, note_type) in enumerate(zip(times, types, strict=True)):
            combo = max(index, 1) if note_type == TICK else index + 1
            factor = 1.0
            for start, skill in zip(skill_times, skills, strict=True):
                if start <= time + 0.008 < start + 5.0:
                    factor = f32(factor + f32(skill / 100.0))
            coefficient = f32(f32(factor * WEIGHTS[note_type]) * combo_coefficient(combo))
            expected.append(max(f32(coefficient * base_note), 1.0))
            total = f32(total + expected[-1])

        detail = self.calculate(chart(times, types, skill_times), skills, power=power, play_level=play_level)
        self.assertEqual([note["score"] for note in detail["notes"]], expected)
        self.assertEqual(detail["total"], math.floor(total))


if __name__ == "__main__":
    unittest.main()
