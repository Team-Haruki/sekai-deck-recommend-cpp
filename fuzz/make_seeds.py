#!/usr/bin/env python3
"""Generate the SYNTHETIC fixture set and seed corpora used by fuzz/ and tools/sanitize/.

    python fuzz/make_seeds.py            # rewrites fuzz/data and fuzz/corpus

Everything here is invented: a dozen cards, 26 characters, a marathon, a cheerful
carnival and two world-bloom events, modelled on tests/test_binding_smoke.py's
wl3_rule_master_data. NEVER copy real masterdata, music metas or user suites
into this directory (they are local-only fixtures, see AGENTS.md).
"""
import json
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = HERE / "data"
CORPUS = HERE / "corpus"

MARATHON, CHEERFUL, WL_EVENT, WL_OLD = 300, 301, 202, 163
UNITS = ("light_sound", "idol", "street", "theme_park", "school_refusal")
ATTRS = ("cute", "cool", "pure", "happy", "mysterious")

REQUIRED = """
areaItemLevels areaItems areas cardEpisodes cards cardRarities characterRanks
eventCards eventDeckBonuses eventExchangeSummaries events eventItems
eventRarityBonusRates gameCharacters gameCharacterUnits honors masterLessons
musicDifficulties musics musicVocals shopItems skills
worldBloomDifferentAttributeBonuses worldBlooms worldBloomSupportDeckBonuses
""".split()
OPTIONAL = """
configs worldBloomSupportDeckUnitEventLimitedBonuses cardMysekaiCanvasBonuses
eventCardBonusLimits eventHonorBonuses
eventMysekaiFixtureGameCharacterPerformanceBonusLimits eventSkillScoreUpLimits
ingameCombos ingameNotes mysekaiFixtureGameCharacterGroups
mysekaiFixtureGameCharacterGroupPerformanceBonuses mysekaiGates mysekaiGateLevels
""".split()

# card id -> (character id, rarity, attr index, support unit, skill id)
CARDS = {
    1: (1, "rarity_4", 0, "none", 1),
    2: (5, "rarity_4", 1, "none", 2),
    3: (9, "rarity_4", 2, "none", 1),
    4: (13, "rarity_4", 3, "none", 3),
    5: (17, "rarity_4", 4, "none", 1),
    6: (2, "rarity_3", 0, "none", 1),
    7: (6, "rarity_birthday", 0, "none", 2),
    8: (21, "rarity_4", 0, "light_sound", 1),
    9: (22, "rarity_2", 1, "idol", 1),
    10: (1, "rarity_1", 2, "none", 1),
    11: (14, "rarity_3", 3, "none", 3),
    12: (18, "rarity_4", 4, "none", 2),
}


def unit_of(character_id):
    return "piapro" if character_id > 20 else UNITS[(character_id - 1) // 4]


def card(card_id):
    character_id, rarity, attr, support_unit, skill_id = CARDS[card_id]
    c = {
        "id": card_id,
        "seq": card_id,
        "characterId": character_id,
        "cardRarityType": rarity,
        "attr": ATTRS[attr],
        "supportUnit": support_unit,
        "skillId": skill_id,
        "releaseAt": 0,
        "cardParameters": [
            {"cardLevel": level, "cardParameterType": p, "power": 20000 + 100 * level + 500 * i}
            for level in (1, 2)
            for i, p in enumerate(("param1", "param2", "param3"))
        ],
    }
    if rarity in ("rarity_3", "rarity_4"):
        c["specialTrainingPower1BonusFixed"] = 400
        c["specialTrainingPower2BonusFixed"] = 400
        c["specialTrainingPower3BonusFixed"] = 400
    if skill_id == 2:
        c["specialTrainingSkillId"] = 3
    return c


def skill(skill_id, effects):
    return {
        "id": skill_id,
        "skillEffects": [
            {
                "id": skill_id * 10 + n,
                "skillEffectType": kind,
                "skillEffectDetails": [
                    {"id": skill_id * 10 + n, "level": lvl, "activateEffectValue": v1 + 10 * (lvl - 1), **extra}
                    for lvl in (1, 2)
                ],
                **({"skillEnhance": enhance} if enhance else {}),
            }
            for n, (kind, v1, extra, enhance) in enumerate(effects)
        ],
    }


def master_data():
    rarities = ["rarity_1", "rarity_2", "rarity_3", "rarity_4", "rarity_birthday"]
    d = {k: [] for k in REQUIRED + OPTIONAL}
    d["cards"] = [card(i) for i in CARDS]
    d["cardRarities"] = [
        {"cardRarityType": r, "maxLevel": 2, "trainingMaxLevel": 2, "maxSkillLevel": 2} for r in rarities
    ]
    d["cardEpisodes"] = [
        {"id": i * 2 + n, "seq": n, "cardId": i, "power1BonusFixed": 50, "power2BonusFixed": 50,
         "power3BonusFixed": 50, "cardEpisodePartType": part}
        for i in CARDS for n, part in enumerate(("first_part", "second_part"))
    ]
    d["masterLessons"] = [
        {"cardRarityType": r, "masterRank": mr, "power1BonusFixed": 30 * mr,
         "power2BonusFixed": 30 * mr, "power3BonusFixed": 30 * mr}
        for r in rarities for mr in range(1, 6)
    ]
    d["gameCharacters"] = [{"id": c, "unit": unit_of(c)} for c in range(1, 27)]
    d["gameCharacterUnits"] = [{"id": c, "gameCharacterId": c, "unit": unit_of(c)} for c in range(1, 27)]
    d["gameCharacterUnits"] += [
        {"id": 100 + n, "gameCharacterId": 21, "unit": u} for n, u in enumerate(UNITS, 1)
    ] + [{"id": 110 + n, "gameCharacterId": 22, "unit": u} for n, u in enumerate(UNITS, 1)]
    d["characterRanks"] = [
        {"id": c * 10 + r, "characterId": c, "characterRank": r, "power1BonusRate": 0.1 * r,
         "power2BonusRate": 0.1 * r, "power3BonusRate": 0.1 * r}
        for c in range(1, 27) for r in (1, 2)
    ]
    d["skills"] = [
        skill(1, [("score_up", 100, {"activateEffectDuration": 5}, None)]),
        skill(2, [("score_up", 60, {}, None),
                  ("other_member_score_up_reference_rate", 50, {"activateEffectValue2": 70}, None)]),
        skill(3, [("score_up", 80, {}, {"skillEnhanceType": "sub_unit_score_up",
                                       "activateEffectValueType": "rate", "activateEffectValue": 10,
                                       "skillEnhanceCondition": {"id": 1, "seq": 1, "unit": "street"}}),
                  ("life_recovery", 300, {}, None)]),
    ]
    d["events"] = [
        {"id": MARATHON, "eventType": "marathon", "unit": "none"},
        {"id": CHEERFUL, "eventType": "cheerful_carnival", "unit": "idol"},
        {"id": WL_EVENT, "eventType": "world_bloom", "unit": "light_sound"},
        {"id": WL_OLD, "eventType": "world_bloom", "unit": "none"},
    ]
    d["eventCards"] = [
        {"id": n, "eventId": ev, "cardId": cid, "bonusRate": 20, "leaderBonusRate": 0}
        for n, (ev, cid) in enumerate(
            [(MARATHON, 1), (MARATHON, 2), (CHEERFUL, 3), (WL_EVENT, 1), (WL_EVENT, 8), (WL_OLD, 4)], 1)
    ]
    d["eventDeckBonuses"] = [
        {"id": n, "eventId": ev, "gameCharacterUnitId": cu, "cardAttr": attr, "bonusRate": rate}
        for n, (ev, cu, attr, rate) in enumerate([
            (MARATHON, 1, "cute", 50), (MARATHON, 5, "cute", 50), (MARATHON, 9, "cute", 50),
            (MARATHON, 101, "cute", 50), (MARATHON, None, "cute", 25),
            (CHEERFUL, 5, "cool", 50), (CHEERFUL, 6, "cool", 50), (CHEERFUL, 111, "cool", 50),
        ], 1)
    ]
    for b in d["eventDeckBonuses"]:
        if b["gameCharacterUnitId"] is None:
            del b["gameCharacterUnitId"]
    d["eventRarityBonusRates"] = [
        {"id": n, "cardRarityType": r, "masterRank": mr, "bonusRate": 5 + mr}
        for n, (r, mr) in enumerate(((r, mr) for r in rarities for mr in range(0, 6)), 1)
    ]
    d["eventItems"] = [{"id": 1, "eventId": MARATHON}]
    d["eventHonorBonuses"] = [{"id": 1, "eventId": MARATHON, "honorId": 301, "leaderGameCharacterId": 1, "bonusRate": 50}]
    d["honors"] = [
        {"id": 301, "assetbundleName": "honor_top_001000_event_wl_3rd_part1_cp1",
         "levels": [{"honorId": 301, "level": 1, "bonus": 10}]},
        {"id": 302, "assetbundleName": "honor_top_001000_event_wl_2nd_part1_cp1",
         "levels": [{"honorId": 302, "level": 1, "bonus": 0}, {"honorId": 302, "level": 2, "bonus": 5}]},
    ]
    d["worldBloomDifferentAttributeBonuses"] = [{"attributeCount": n, "bonusRate": 5 * n} for n in range(1, 6)]
    d["worldBlooms"] = [
        {"id": 1, "eventId": WL_EVENT, "gameCharacterId": 1, "chapterNo": 1, "worldBloomChapterType": "game_character"},
        {"id": 2, "eventId": WL_EVENT, "gameCharacterId": 5, "chapterNo": 2, "worldBloomChapterType": "game_character"},
        {"id": 3, "eventId": WL_OLD, "gameCharacterId": 1, "chapterNo": 1, "worldBloomChapterType": "game_character"},
    ]
    d["worldBloomSupportDeckUnitEventLimitedBonuses"] = [
        {"id": 1, "eventId": WL_EVENT, "gameCharacterId": 1, "cardId": 10, "bonusRate": 20},
    ]
    d["worldBloomSupportDeckBonuses"] = [
        {"cardRarityType": r,
         "worldBloomSupportDeckCharacterBonuses": [
             {"id": 1, "worldBloomSupportDeckCharacterType": "specific", "bonusRate": 5.5},
             {"id": 2, "worldBloomSupportDeckCharacterType": "others", "bonusRate": 0.5}],
         "worldBloomSupportDeckMasterRankBonuses": [{"id": mr, "masterRank": mr, "bonusRate": 0.1 * mr} for mr in range(6)],
         "worldBloomSupportDeckSkillLevelBonuses": [{"id": sl, "skillLevel": sl, "bonusRate": 0.1 * sl} for sl in (1, 2)]}
        for r in rarities
    ]
    d["areas"] = [{"id": 1, "areaType": "spirit_world"}]
    d["areaItems"] = [{"id": 1, "areaId": 1}, {"id": 2, "areaId": 1}]
    d["areaItemLevels"] = [
        {"areaItemId": 1, "level": lvl, "targetUnit": "any", "targetCardAttr": "any", "targetGameCharacterId": 1,
         "power1BonusRate": lvl, "power1AllMatchBonusRate": lvl, "power2BonusRate": lvl,
         "power2AllMatchBonusRate": lvl, "power3BonusRate": lvl, "power3AllMatchBonusRate": lvl}
        for lvl in (1, 2)
    ] + [
        {"areaItemId": 2, "level": lvl, "targetUnit": "light_sound", "targetCardAttr": "any",
         "power1BonusRate": lvl, "power1AllMatchBonusRate": 2 * lvl, "power2BonusRate": lvl,
         "power2AllMatchBonusRate": 2 * lvl, "power3BonusRate": lvl, "power3AllMatchBonusRate": 2 * lvl}
        for lvl in (1, 2)
    ]
    d["shopItems"] = [
        {"id": sid, "resourceBoxId": sid, "costs": [
            {"shopItemId": sid, "seq": 1, "cost": {"resourceId": 0, "resourceType": "coin", "quantity": 1000}},
            {"shopItemId": sid, "seq": 2, "cost": {"resourceId": 17, "resourceType": "material", "quantity": 5}}]}
        for sid in range(1001, 1031)
    ]
    d["musics"] = [{"id": 1, "publishedAt": 0}, {"id": 2, "publishedAt": 0}]
    d["musicDifficulties"] = [
        {"id": m * 10 + n, "musicId": m, "musicDifficulty": diff, "playLevel": 10 + 5 * n, "totalNoteCount": 100 * (n + 1) if m == 1 else 0}
        for m in (1, 2) for n, diff in enumerate(("easy", "normal", "hard", "expert", "master"))
    ]
    d["musicVocals"] = [{"id": 1, "musicId": 1, "characters": [{"characterType": "game_character", "characterId": 1}]}]
    d["configs"] = [{"configKey": "event_score_ceiling", "value": "3000000"}]
    d["cardMysekaiCanvasBonuses"] = [
        {"id": n, "cardRarityType": r, "power1BonusFixed": 100, "power2BonusFixed": 100, "power3BonusFixed": 100}
        for n, r in enumerate(rarities, 1)
    ]
    d["mysekaiGates"] = [{"id": n, "unit": u, "mysekaiGateType": "unit"} for n, u in enumerate(UNITS, 1)]
    d["mysekaiGateLevels"] = [
        {"id": g * 100 + lvl, "mysekaiGateId": g, "level": lvl, "powerBonusRate": 0.1 * lvl}
        for g in range(1, 6) for lvl in (1, 2)
    ]
    d["mysekaiFixtureGameCharacterGroups"] = [{"id": c, "groupId": c, "gameCharacterId": c} for c in range(1, 27)]
    d["mysekaiFixtureGameCharacterGroupPerformanceBonuses"] = [
        {"id": c, "mysekaiFixtureGameCharacterGroupId": c, "bonusRate": 1} for c in range(1, 27)
    ]
    d["eventMysekaiFixtureGameCharacterPerformanceBonusLimits"] = [{"id": 1, "eventId": WL_EVENT, "bonusRateLimit": 20}]
    d["eventSkillScoreUpLimits"] = [{"id": 1, "eventId": WL_EVENT, "scoreUpRateLimit": 140}]
    d["eventCardBonusLimits"] = [{"id": 1, "eventId": WL_EVENT, "memberCountLimit": 4}]
    d["ingameCombos"] = [
        {"id": 1, "fromCount": 1, "toCount": 100, "scoreCoefficient": 1.0},
        {"id": 2, "fromCount": 101, "toCount": 99999, "scoreCoefficient": 1.1},
    ]
    d["ingameNotes"] = [
        {"id": n, "ingameNoteType": t, "scoreCoefficient": c}
        for n, (t, c) in enumerate((("normal", 10.0), ("critical", 20.0), ("long", 1.0), ("flick", 10.0)), 1)
    ]
    d["ingameNotes"].append({"id": 9, "ingameNoteType": "long_combo_auto", "scoreCoefficient": 1.0})
    return d


def music_metas():
    out = []
    for music_id in (1, 2):
        for diff in ("easy", "normal", "hard", "expert", "master"):
            out.append({
                "music_id": music_id, "difficulty": diff, "music_time": 100.0 + music_id,
                "event_rate": 100 + music_id, "base_score": 1.0, "base_score_auto": 0.7,
                "skill_score_solo": [0.03, 0.04, 0.05, 0.04, 0.05, 0.03],
                "skill_score_auto": [0.02, 0.03, 0.04, 0.03, 0.04, 0.02],
                "skill_score_multi": [0.03, 0.04, 0.05, 0.04, 0.08, 0.03],
                "fever_score": 0.2, "fever_end_time": 90, "tap_count": 500,
            })
    return out


def user_data(card_ids=tuple(CARDS), compact=False):
    cards = []
    for n, cid in enumerate(card_ids):
        cards.append({
            "userId": 1, "cardId": cid, "level": 1 + n % 2, "skillLevel": 1 + n % 2, "masterRank": n % 6,
            "specialTrainingStatus": "done" if n % 3 == 0 else "not_doing",
            "defaultImage": "special_training" if n % 3 == 0 else "original",
            "episodes": [{"cardEpisodeId": cid * 2, "scenarioStatus": "already_read"}],
        })
    chars = sorted({CARDS[c][0] for c in card_ids})
    return {
        "userGamedata": {"userId": 1, "rank": 100},
        "userAreas": [{"areaId": 1, "areaItems": [{"areaItemId": 1, "level": 2}, {"areaItemId": 2, "level": 1}]}],
        "userCards": cards,
        "userCharacters": [{"characterId": c, "characterRank": 2} for c in range(1, 27)],
        "userChallengeLiveSoloDecks": [],
        "userDecks": [],
        "userHonors": [{"honorId": 301, "level": 1}],
        "userMysekaiCanvases": [{"cardId": 1, "quantity": 1}],
        "userMysekaiFixtureGameCharacterPerformanceBonuses": [
            {"gameCharacterId": c, "totalBonusRate": 50} for c in chars
        ],
        "userMysekaiGates": [{"mysekaiGateId": 1, "mysekaiGateLevel": 2}],
        "userWorldBloomSupportDecks": [],
    }


def sus_chart():
    """120 BPM, six skills, a note at the end of every skill window, long notes, trace, flick and Fever."""
    lines = ['#TITLE "synthetic"', '#REQUEST "ticks_per_beat 480"', '#00002: 4', '#BPM01: 120', '#BPM02: 90.5',
             '#00008: 01', '#02408: 0002', "#TIL00: \"0'0:1.0, 4'960:0.5, 5'0:1.0\"", '#0061f: 11', '#0101f: 21']
    for k in range(6):
        bar = 4 * k + 1
        lines += [f'#{bar:03d}10: 41', f'#{bar + 1:03d}12: 11002161', f'#{bar + 1:03d}54: 11003141',
                  f'#{bar + 2:03d}12: 0011', f'#{bar + 1:03d}36a: 12003252', f'#{bar + 2:03d}36a: 00220000',
                  f'#{bar + 2:03d}16: 0051', f'#{bar + 2:03d}56: 0011']
    return '\n'.join(lines) + '\n'


def options_seeds():
    base = {"region": "jp", "music_id": 1, "music_diff": "expert", "limit": 3, "timeout_ms": 50}
    fixed_ga = {"ga_options": {"seed": 1, "max_iter": 5, "pop_size": 20, "parent_size": 4, "elite_size": 1}}
    seeds = {
        "marathon_dfs": {"live_type": "multi", "event_id": MARATHON, "algorithm": "dfs", "target": "score"},
        "marathon_ga": {"live_type": "multi", "event_id": MARATHON, "algorithm": "ga", **fixed_ga},
        "marathon_xbb_skill": {"live_type": "solo", "event_id": MARATHON, "algorithm": "xbb", "target": "skill"},
        "cheerful_sa": {"live_type": "cheerful", "event_id": CHEERFUL, "algorithm": "sa",
                        "sa_options": {"seed": 1, "max_iter": 200, "run_num": 1, "time_limit_ms": 20}},
        "wl_chapter": {"live_type": "multi", "event_id": WL_EVENT, "world_bloom_character_id": 1,
                       "algorithm": "dfs", "target": "power"},
        "wl_finale": {"live_type": "multi", "world_bloom_finale_turn": 3, "forcedLeaderCharacterId": 1,
                      "algorithm": "dfs", "target": "power", "member": 5},
        "wl3_fake": {"live_type": "auto", "world_bloom_event_turn": 3, "world_bloom_character_id": 5,
                     "algorithm": "dfs_ga", **fixed_ga},
        "challenge": {"live_type": "challenge", "challenge_live_character_id": 1, "algorithm": "dfs"},
        "challenge_auto_rl": {"live_type": "challenge_auto", "challenge_live_character_id": 1, "algorithm": "rl"},
        "mysekai": {"live_type": "mysekai", "event_id": MARATHON, "algorithm": "dfs"},
        "bonus_list": {"live_type": "multi", "event_id": MARATHON, "target": "bonus",
                       "target_bonus_list": [50, 100, 150], "algorithm": "dfs"},
        "fixed_specific": {"live_type": "multi", "event_id": MARATHON, "fixed_cards": [1, 2], "fixed_characters": [1],
                           "skill_order_choose_strategy": "specific", "specific_skill_order": [4, 3, 2, 1, 0],
                           "multi_live_teammate_score_up": 200, "multi_live_teammate_power": 250000,
                           "algorithm": "dfs"},
        "chart_micro": {"live_type": "solo", "event_id": MARATHON, "algorithm": "xbb", "music_id": 2,
                        "music_chart": sus_chart(), "micro_options": {"enabled": True, "fps": 60, "hit_bias_ms": -4}},
        "chart_multi": {"live_type": "multi", "event_id": MARATHON, "algorithm": "dfs", "music_id": 2,
                        "music_chart": sus_chart(), "micro_options": {"enabled": True, "success_rate": 0.9}},
        "custom_bonus": {"live_type": "multi", "event_type": "marathon", "custom_bonus_attr": "cute",
                         "custom_bonus_character_ids": [1, 21],
                         "custom_bonus_character_support_units": {"21": "light_sound"}, "algorithm": "dfs",
                         "rarity_4_config": {"master_max": True, "skill_max": True, "level_max": True},
                         "single_card_configs": [{"card_id": 2, "disable": True}]},
        "memory_event": {"live_type": "multi", "event_me_unit": "idol", "target": "power", "algorithm": "dfs"},
        "member3_unit_attr": {"live_type": "solo", "event_attr": "cool", "event_unit": "street", "member": 3,
                              "multi_unit_bonus_evaluation": "force_on", "algorithm": "xbb"},
        "inline_userdata": {"live_type": "multi", "event_id": MARATHON, "algorithm": "dfs",
                            "user_data": user_data((1, 2, 3, 4, 5, 6))},
        "region_tw": {"region": "tw", "live_type": "multi", "event_id": MARATHON, "algorithm": "dfs"},
        "music_entry": {"_entry": "music", "live_type": "multi", "event_id": MARATHON,
                        "deck": {"total_power": 250000, "event_bonus_rate": 100, "multi_live_score_up": 1.5,
                                 "cards": [{"card_id": i, "level": 2, "skill_level": 1, "total_power": 50000,
                                            "skill_score_up": 100, "event_bonus_rate": 20} for i in (1, 2, 3, 4, 5)]}},
        "exact_entry": {"_entry": "exact_live", "live_type": "solo", "power": 250000, "play_level": 30,
                        "skills": [100, 80, 60, 40, 20, 100],
                        "music_score": {"notes": [{"time": t / 10.0, "type": 1 + t % 3} for t in range(60)],
                                        "skills": [{"time": t} for t in (1, 2, 3, 4, 5, 6)],
                                        "fevers": [{"time": 2.0}, {"time": 4.0}]}},
        "exact_multi_entry": {"_entry": "exact_live", "live_type": "multi", "power": 250000,
                              "multi_sum_power": 1200000, "play_level": 26, "skills": [200, 180.5],
                              "music_score": {"notes": [{"time": t / 10.0, "type": 9 if t % 3 else 1}
                                                        for t in range(120)],
                                              "skills": [{"time": 1}, {"time": 5.5}],
                                              "fevers": [{"time": 2.0}, {"time": 4.0}]}},
        "area_entry": {"_entry": "area_items", "card_ids": [1, 2, 3, 4, 5],
                       "user_data": user_data()},
        "wl_support_entry": {"_entry": "wl_support", "event_id": WL_EVENT, "world_bloom_character_id": 1,
                             "user_data": user_data()},
    }
    return {name: {**base, **s} for name, s in seeds.items()}


def write_json(path, obj):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n")


def main():
    for d in (DATA, CORPUS):
        if d.exists():
            shutil.rmtree(d)
    md = master_data()
    for key, rows in md.items():
        write_json(DATA / "masterdata" / f"{key}.json", rows)
    write_json(DATA / "musicmetas.json", music_metas())
    write_json(DATA / "userdata.json", user_data())

    # userdata harness: whole suite objects
    write_json(CORPUS / "userdata" / "full.json", user_data())
    write_json(CORPUS / "userdata" / "small.json", user_data((1, 8, 9)))
    write_json(CORPUS / "userdata" / "empty.json", user_data(()))

    # masterdata harness: <1 byte key index><file contents>; key order = sorted(REQUIRED + OPTIONAL)
    keys = sorted(REQUIRED + OPTIONAL)
    for i, key in enumerate(keys):
        p = CORPUS / "masterdata" / f"{i:02d}_{key}.bin"
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(bytes([i]) + json.dumps(md[key], separators=(",", ":")).encode())

    for name, opts in options_seeds().items():
        write_json(CORPUS / "options" / f"{name}.json", opts)

    write_json(CORPUS / "musicmetas" / "metas.json", music_metas())
    write_json(CORPUS / "musicmetas" / "one.json", music_metas()[3:4])

    # chart harness: <1 byte timing options><SUS text>
    chart = CORPUS / "chart" / "synthetic.bin"
    chart.parent.mkdir(parents=True, exist_ok=True)
    chart.write_bytes(b"\x6d" + sus_chart().encode())


if __name__ == "__main__":
    main()
