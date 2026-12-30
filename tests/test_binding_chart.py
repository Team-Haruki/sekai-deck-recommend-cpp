"""Chart based scoring and micro-timing: a synthetic SUS chart checked against scores computed here."""

import itertools
import json
import math
import unittest

from test_binding_engine_robustness import EngineRobustnessBase
from test_binding_smoke import PINNED_EVENT_ID, binding, pinned_marathon_master_data, wl3_test_card

POWER = 45000
SCORE_UPS = (150, 60, 100, 80, 120)
CARDS = {card_id: character_id for card_id, character_id in zip(range(1, 6), (1, 5, 9, 13, 17))}
PLAY_LEVEL = 25

TAPS_BEFORE_FIRST_SKILL = 3
LONG_WEIGHTS = [20] + [1] * 7 + [20]    # critical head, combo ticks, tail
FINAL_TAPS = 100


def synthetic_chart():
    """120 BPM, 4/4: a bar is 2 s. Skill k starts at bar 4k+1 and lasts 2.5 bars.

    Window k holds k+1 taps; one more tap sits exactly at the end of windows 0 and 3.
    """
    lines = [
        "#TITLE \"synthetic\"",
        "#REQUEST \"ticks_per_beat 480\"",
        "#00002: 4",
        "#BPM01: 120",
        "#00008: 01",
        "#00012: " + "11" * TAPS_BEFORE_FIRST_SKILL,
    ]
    for k in range(6):
        lines.append("#%03d10: 41" % (4 * k + 1))
        for lane in range(k + 1):
            lines.append("#%03d1%x: 11" % (4 * k + 2, lane + 2))
        if k in (0, 3):
            lines.append("#%03d12: 0011" % (4 * k + 3))
    lines += [
        "#0021f: 11",               # Fever chance, then Fever itself at bar 10 (window 2)
        "#0101f: 21",
        "#02612: 21",               # critical long note over one bar
        "#02632a: 11",
        "#02732a: 21",
        "#02812: " + "11" * FINAL_TAPS,
    ]
    return "\n".join(lines) + "\n"


def expected_notes():
    """(weight, skill window or None, is a combo tick), in order"""
    notes = [(10, None, False)] * TAPS_BEFORE_FIRST_SKILL
    for k in range(6):
        notes += [(10, k, False)] * (k + 1)
        if k in (0, 3):
            notes.append((10, None, False))
    for index, weight in enumerate(LONG_WEIGHTS):
        notes.append((weight, None, 0 < index < len(LONG_WEIGHTS) - 1))
    return notes + [(10, None, False)] * FINAL_TAPS


NOTES = expected_notes()
# Fever starts together with the first tap of window 2: after the taps of windows 0 and 1 and one window end.
FEVER_FIRST = TAPS_BEFORE_FIRST_SKILL + 1 + 1 + 2
LEVEL_FACTOR = 1 + (PLAY_LEVEL - 5) * 0.005


def combo_factor(index, tick):
    combo = index if tick else index + 1
    return 1 + 0.01 * min(max(combo - 1, 0) // 100, 10)


def live_score(power, slot_score_ups, micro=()):
    """micro: (skill window, probability) of the two taps at a window end"""
    per_weight = 4 * power * LEVEL_FACTOR / sum(note[0] for note in NOTES)
    total = 0
    for index, (weight, window, tick) in enumerate(NOTES):
        rate = 1 + (slot_score_ups[window] / 100 if window is not None else 0)
        total += per_weight * weight * rate * combo_factor(index, tick)
    for window, probability in micro:
        total += per_weight * 10 * slot_score_ups[window] / 100 * probability
    return total


def skill_orders():
    return [order + (SCORE_UPS[0],) for order in itertools.permutations(SCORE_UPS)]


def normal_cdf(x):
    return 0.5 * math.erfc(-x / math.sqrt(2))


def settle_probability(low, high, aim, sigma, frame, steps=20000):
    """Hit at N(aim, sigma), settled up to one frame later: midpoint rule over that delay."""
    total = 0
    for step in range(steps):
        delay = frame * (step + 0.5) / steps
        total += normal_cdf((high - delay - aim) / sigma) - normal_cdf((low - delay - aim) / sigma)
    return total / steps


class ChartScoreTests(EngineRobustnessBase):
    def setUp(self):
        data = pinned_marathon_master_data()
        cards, skills = [], []
        for card_id, character_id in CARDS.items():
            card = wl3_test_card(card_id, character_id)
            card["skillId"] = card_id
            for parameter in card["cardParameters"]:
                parameter["power"] = POWER // 3
            cards.append(card)
            skills.append(
                {
                    "id": card_id,
                    "skillEffects": [
                        {
                            "id": card_id,
                            "skillEffectType": "score_up",
                            "skillEffectDetails": [
                                {"id": card_id, "level": 1, "activateEffectValue": SCORE_UPS[card_id - 1]}
                            ],
                        }
                    ],
                }
            )
        data["cards"] = json.dumps(cards)
        data["skills"] = json.dumps(skills)
        data["musicDifficulties"] = json.dumps(
            [
                {
                    "id": 1,
                    "musicId": 1,
                    "musicDifficulty": "expert",
                    "playLevel": PLAY_LEVEL,
                    "totalNoteCount": len(NOTES),
                }
            ]
        )
        self.master_data = data
        self.engine = self.make_engine(data)

    def recommend(self, engine=None, **extra):
        extra = {"live_type": "solo", "algorithm": "xbb", "music_chart": synthetic_chart(), **extra}
        return (engine or self.engine).recommend(self.options(CARDS, **extra))

    def test_solo_scores_of_every_order_strategy(self):
        scores = [live_score(5 * POWER, order) for order in skill_orders()]
        expected = {"average": sum(scores) / len(scores), "max": max(scores), "min": min(scores)}
        for strategy, score in expected.items():
            with self.subTest(strategy=strategy):
                result = self.recommend(skill_order_choose_strategy=strategy)
                deck = result.decks[0]
                self.assertEqual(result.score_source, "chart")
                self.assertIsNone(result.chart_error)
                self.assertEqual(result.micro_points, [])
                self.assertEqual(deck.total_power, 5 * POWER)
                self.assertAlmostEqual(deck.chart_score.score, score, delta=3)
                self.assertAlmostEqual(deck.chart_score.score_min, min(scores), delta=3)
                self.assertAlmostEqual(deck.chart_score.score_max, max(scores), delta=3)
                self.assertIsNone(deck.chart_score.micro_score)
                self.assertIsNone(deck.chart_score.micro_score_max)
                self.assertEqual(deck.live_score, deck.chart_score.score)

    def test_specific_order(self):
        order = [2, 0, 4, 1, 3]
        deck = self.recommend(skill_order_choose_strategy="specific", specific_skill_order=order).decks[0]
        ups = [card.skill_score_up for card in deck.cards]
        self.assertAlmostEqual(deck.live_score, live_score(5 * POWER, [ups[i] for i in order] + [ups[0]]), delta=3)
        self.assertEqual(deck.chart_score.score_min, deck.live_score)
        self.assertEqual(deck.chart_score.score_max, deck.live_score)

    def test_event_point_is_averaged_over_the_skill_orders(self):
        deck = self.recommend().decks[0]
        bonus = 1 + deck.event_bonus_rate / 100
        points = [int((100 + int(live_score(5 * POWER, order)) // 20000) * bonus) for order in skill_orders()]
        self.assertGreater(len(set(points)), 1)
        self.assertAlmostEqual(deck.score, sum(points) / len(points), delta=1)

    def test_micro_points_with_a_given_success_rate(self):
        orders = skill_orders()
        for rate in (0, 0.5, 1):
            with self.subTest(rate=rate):
                result = self.recommend(micro_options={"enabled": True, "success_rate": rate})
                self.assertEqual([point.skill_index for point in result.micro_points], [0, 3])
                for point in result.micro_points:
                    self.assertEqual((point.note_type, point.critical), ("normal", False))
                    self.assertEqual(point.success_rate, rate)
                    self.assertAlmostEqual(point.earliest_ms, -2500 / 60, places=3)
                    self.assertAlmostEqual(point.latest_ms, 0, places=3)
                chart = result.decks[0].chart_score

                def average(probability):
                    micro = [(0, probability), (3, probability)]
                    return sum(live_score(5 * POWER, order, micro) for order in orders) / len(orders)

                self.assertAlmostEqual(chart.score, average(0), delta=3)
                self.assertAlmostEqual(chart.micro_score, average(rate), delta=3)
                self.assertAlmostEqual(chart.micro_score_max, average(1), delta=3)
                self.assertEqual(result.decks[0].live_score, chart.micro_score)

    def test_estimated_success_rate(self):
        for options in ({}, {"fps": 60}, {"hit_sigma_ms": 6}, {"hit_bias_ms": -16}, {"hit_bias_ms": 10, "fps": 144}):
            with self.subTest(options=options):
                frame = 1000 / options.get("fps", 120)
                low, high = -2500 / 60, 0
                aim = (low + high - frame) / 2
                expected = settle_probability(
                    low, high, aim + options.get("hit_bias_ms", 0), options.get("hit_sigma_ms", 13), frame, 400
                )
                for point in self.recommend(micro_options={"enabled": True, **options}).micro_points:
                    self.assertAlmostEqual(point.aim_ms, aim, places=3)
                    self.assertAlmostEqual(point.success_rate, expected, places=4)

    def test_perfectly_precise_hits_always_succeed(self):
        result = self.recommend(micro_options={"enabled": True, "hit_sigma_ms": 0})
        self.assertEqual([point.success_rate for point in result.micro_points], [1, 1])

    def test_multi_live_counts_fever(self):
        deck = self.recommend(live_type="multi", multi_live_teammate_score_up=100, multi_live_teammate_power=200000).decks[0]
        without_fever = synthetic_chart().replace("#0101f: 21\n", "")
        plain = self.recommend(
            live_type="multi", multi_live_teammate_score_up=100, multi_live_teammate_power=200000,
            music_chart=without_fever,
        ).decks[0]
        own = deck.multi_live_score_up
        slots = ((own + 4 * 100) / 5,) * 5 + (own,)
        power = deck.total_power
        base = live_score(power, slots) + 5 * 0.015 * (power + 4 * 200000)
        # Fever ends at the moment of its len(NOTES) // 10-th note, which is no longer covered.
        per_weight = 4 * power * LEVEL_FACTOR / sum(note[0] for note in NOTES)
        last_time_index = FEVER_FIRST + len(NOTES) // 10 - 1
        fever = 0
        for weight, window, _ in NOTES[FEVER_FIRST:last_time_index]:
            if window == NOTES[last_time_index][1]:
                continue    # a chord with that note
            fever += 0.5 * per_weight * weight * (1 + (slots[window] / 100 if window is not None else 0))
        self.assertAlmostEqual(plain.live_score, base, delta=3)
        self.assertAlmostEqual(deck.live_score, base + fever, delta=3)

    def test_multi_live_micro_timing(self):
        """Every window counts, teammates' skills included; the window 3 point is in Fever (x1.5)."""
        for live_type in ("multi", "cheerful"):
            with self.subTest(live_type=live_type):
                engine = self.engine
                if live_type == "cheerful":
                    data = dict(self.master_data)
                    data["events"] = json.dumps([{"id": PINNED_EVENT_ID, "eventType": "cheerful_carnival"}])
                    engine = self.make_engine(data)
                result = self.recommend(
                    engine, live_type=live_type, multi_live_teammate_score_up=100, multi_live_teammate_power=200000,
                    micro_options={"enabled": True, "success_rate": 0.5},
                )
                deck = result.decks[0]
                rate = (deck.multi_live_score_up + 4 * 100) / 5 / 100
                per_weight = 4 * deck.total_power * LEVEL_FACTOR / sum(note[0] for note in NOTES)
                gain = per_weight * 10 * rate * (1 + 1.5)
                self.assertEqual([point.skill_index for point in result.micro_points], [0, 3])
                self.assertAlmostEqual(result.micro_points[1].skill_score / result.micro_points[0].skill_score, 1.5)
                self.assertAlmostEqual(deck.chart_score.micro_score - deck.chart_score.score, gain / 2, delta=3)
                self.assertAlmostEqual(deck.chart_score.micro_score_max - deck.chart_score.score, gain, delta=3)
                self.assertEqual(deck.live_score, deck.chart_score.micro_score)

    def test_auto_live_ignores_micro_timing(self):
        result = self.recommend(live_type="auto", micro_options={"enabled": True})
        self.assertEqual(result.score_source, "chart")
        self.assertEqual(result.micro_points, [])
        self.assertIsNone(result.decks[0].chart_score.micro_score)

    def test_every_algorithm_and_target_reports_chart_scores(self):
        expected = self.recommend().decks[0].chart_score.to_dict()
        for algorithm in ("dfs", "ga", "dfs_ga", "rl", "sa"):
            with self.subTest(algorithm=algorithm):
                self.assertEqual(self.recommend(algorithm=algorithm).decks[0].chart_score.to_dict(), expected)
        for target in ("power", "skill", "bonus"):
            with self.subTest(target=target):
                self.assertEqual(self.recommend(target=target).decks[0].chart_score.score, expected["score"])

    def test_unusable_charts_fall_back_to_the_music_metas(self):
        baseline = self.recommend(music_chart=None)
        self.assertEqual(baseline.score_source, "music_metas")
        self.assertIsNone(baseline.chart_error)
        self.assertIsNone(baseline.chart_error_code)
        self.assertIsNone(baseline.decks[0].chart_score)
        no_skills = "\n".join(line for line in synthetic_chart().splitlines() if not line.endswith("10: 41"))
        cases = {
            "": "no BPM",
            "not a chart": "no BPM",
            no_skills: "no skill events",
            synthetic_chart().replace("#02812: 11", "#02812: 00"): "does not match",
            synthetic_chart().replace("#BPM01: 120", "#BPM01: 0"): "BPM must be",
            synthetic_chart().replace("#00002: 4", "#00002: 0"): "time signature",
        }
        for chart, message in cases.items():
            with self.subTest(message=message):
                result = self.recommend(music_chart=chart, micro_options={"enabled": True})
                self.assertEqual(result.score_source, "music_metas")
                self.assertIn(message, result.chart_error)
                code = "note_count_mismatch" if message == "does not match" else "parse_failed"
                self.assertEqual(result.chart_error_code, code)
                self.assertEqual(result.to_dict()["chart_error_code"], code)
                self.assertEqual(result.micro_points, [])
                self.assertEqual(result.decks[0].to_dict(), baseline.decks[0].to_dict())
        self.master_data["musicDifficulties"] = "[]"
        result = self.recommend(self.make_engine(self.master_data))
        self.assertIn("Music difficulty not found", result.chart_error)
        self.assertEqual(result.chart_error_code, "music_not_found")

    def test_invalid_micro_options_are_rejected(self):
        for options in (
            {"fps": 0}, {"fps": 1e9}, {"fps": math.nan}, {"hit_sigma_ms": -1}, {"hit_sigma_ms": math.inf},
            {"hit_bias_ms": 5000}, {"success_rate": 1.5}, {"success_rate": -0.1},
        ):
            with self.subTest(options=options), self.assertRaisesRegex(ValueError, next(iter(options))):
                self.recommend(micro_options=options)

    def test_micro_timing_is_off_unless_enabled(self):
        plain = self.recommend().to_dict()["decks"]
        for options in ({}, {"success_rate": 1}, {"enabled": False}):
            self.assertEqual(self.recommend(micro_options=options).to_dict()["decks"], plain)

    def test_dict_round_trips(self):
        result = self.recommend(micro_options={"enabled": True})
        self.assertEqual(binding.DeckRecommendResult.from_dict(result.to_dict()).to_dict(), result.to_dict())
        micro = {"enabled": True, "fps": 60.0, "hit_sigma_ms": 10.0, "hit_bias_ms": -3.0, "success_rate": 0.9}
        options = self.options(CARDS, music_chart="chart", micro_options=micro).to_dict()
        self.assertEqual((options["music_chart"], options["micro_options"]), ("chart", micro))


if __name__ == "__main__":
    unittest.main()
