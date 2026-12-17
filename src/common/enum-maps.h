#ifndef ENUM_MAPS_H
#define ENUM_MAPS_H

#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

enum class EnumMap {
    unit,
    attr,
    areaType,
    viewType,
    cardEpisodePartType,
    cardRarityType,
    cardParameterType,
    eventType,
    supportUnitType,
    honorRarity,
    musicDifficulty,
    characterType,
    musicVocalType,
    skillEffectType,
    activateNotesJudgmentType,
    conditionType,
    activateEffectValueType,
    skillEnhanceType,
    worldBloomSupportDeckCharacterType,
    actionSetStatus,
    areaStatus,
    scenarioStatus,
    specialTrainingStatus,
    defaultImage,
    liveType,

    _ENUM_MAP_NUM,
};


// 以下两个表只能在持有enumMapMutex()时访问：并发的recommend/update_*在解析数据时都会插入新枚举
inline std::unordered_map<std::string, int>& getEnumMap(EnumMap map_id) {
    static std::unordered_map<std::string, int> maps[static_cast<int>(EnumMap::_ENUM_MAP_NUM)];
    return maps[static_cast<int>(map_id)];
}

inline std::unordered_map<int, std::string>& getEnumReverseMap(EnumMap map_id) {
    static std::unordered_map<int, std::string> maps[static_cast<int>(EnumMap::_ENUM_MAP_NUM)];
    return maps[static_cast<int>(map_id)];
}

inline std::shared_mutex& enumMapMutex() {
    static std::shared_mutex mutex;
    return mutex;
}

inline int mapEnum(EnumMap map_id, const std::string& key) {
    {
        std::shared_lock<std::shared_mutex> lock(enumMapMutex());
        auto& map = getEnumMap(map_id);
        auto mapIt = map.find(key);
        if (mapIt != map.end())
            return mapIt->second;
    }
    std::unique_lock<std::shared_mutex> lock(enumMapMutex());
    auto& map = getEnumMap(map_id);
    // 释放读锁后可能已被其他线程插入，emplace不会覆盖已有值
    auto [mapIt, inserted] = map.emplace(key, int(map.size()) + 1);
    if (inserted)
        getEnumReverseMap(map_id)[mapIt->second] = key;
    return mapIt->second;
}

// 只查不插：用于不可信输入（请求参数等），避免任意字符串永久撑大全局表
inline std::optional<int> findEnum(EnumMap map_id, const std::string& key) {
    std::shared_lock<std::shared_mutex> lock(enumMapMutex());
    auto& map = getEnumMap(map_id);
    auto mapIt = map.find(key);
    if (mapIt != map.end())
        return mapIt->second;
    return std::nullopt;
}

inline std::string mappedEnumToString(EnumMap map_id, int key)
{
    {
        std::shared_lock<std::shared_mutex> lock(enumMapMutex());
        auto& map = getEnumReverseMap(map_id);
        auto mapIt = map.find(key);
        if (mapIt != map.end())
            return mapIt->second;
    }
    throw std::runtime_error("Key " + std::to_string(key) + " not found in map " + std::to_string(static_cast<int>(map_id)));
}

inline std::vector<int> mapEnumList(EnumMap map_id) {
    std::shared_lock<std::shared_mutex> lock(enumMapMutex());
    std::vector<int> result;
    auto& map = getEnumReverseMap(map_id);
    for (const auto& pair : map) {
        result.push_back(pair.first);
    }
    return result;
}


#endif  // ENUM_MAPS_H
