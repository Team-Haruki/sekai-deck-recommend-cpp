#ifndef MUSIC_META_H
#define MUSIC_META_H

#include "common/collection-utils.h"

#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

struct MusicMeta {
    int music_id;
    int difficulty;
    double music_time;
    double event_rate;
    double base_score;
    double base_score_auto;
    std::vector<double> skill_score_solo;
    std::vector<double> skill_score_auto;
    std::vector<double> skill_score_multi;
    double fever_score;
    double fever_end_time;
    int tap_count;

    static inline std::vector<MusicMeta> fromJsonList(const json_view& jsonData) {
        std::vector<MusicMeta> musicMetas;
        for (const auto& item : jsonData) {
            MusicMeta musicMeta;
            musicMeta.music_id = item.value("music_id", 0);
            musicMeta.difficulty = mapEnum(EnumMap::musicDifficulty, item.value("difficulty", ""));
            musicMeta.music_time = item.value("music_time", 0.0);
            musicMeta.event_rate = item.value("event_rate", 0.0);
            musicMeta.base_score = item.value("base_score", 0.0);
            musicMeta.base_score_auto = item.value("base_score_auto", 0.0);
            musicMeta.skill_score_solo = item.value("skill_score_solo", std::vector<double>());
            musicMeta.skill_score_auto = item.value("skill_score_auto", std::vector<double>());
            musicMeta.skill_score_multi = item.value("skill_score_multi", std::vector<double>());
            musicMeta.fever_score = item.value("fever_score", 0.0);
            musicMeta.fever_end_time = item.value("fever_end_time", 0.0);
            musicMeta.tap_count = item.value("tap_count", 0);
            // live分数按6个技能位逐位读取技能分数表，长度不足会越界读。
            // 只跳过这一条（该歌曲按"未找到"处理），不让整份music metas加载失败
            bool complete = true;
            for (const auto* scores : {&musicMeta.skill_score_solo, &musicMeta.skill_score_auto, &musicMeta.skill_score_multi})
                complete = complete && scores->size() >= 6;
            if (!complete) {
                std::cerr << "[sekai-deck-recommend-cpp] warning: skipping music meta music_id=" << musicMeta.music_id
                          << ": skill_score_solo/auto/multi must each have 6 entries" << std::endl;
                continue;
            }
            musicMetas.push_back(musicMeta);
        }
        return musicMetas;
    }
};

#endif // MUSIC_META_H