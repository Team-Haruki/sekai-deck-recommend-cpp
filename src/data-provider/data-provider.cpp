#include "data-provider.h"

#include <algorithm>
#include <cctype>

void DataProvider::init()
{
    if (inited) return;
    // 初始化结果写入共享的UserData，并发recommend下需要加锁且只执行一次
    std::lock_guard<std::mutex> initLock(userData->finalChapterHonorInitMutex);
    inited = true;
    if (userData->finalChapterHonorInited) return;
    userData->finalChapterHonorInited = true;

    userData->sortedUserHonorIds.clear();
    userData->sortedUserHonorIds.reserve(userData->userHonors.size());
    for (const auto& userHonor : userData->userHonors) {
        userData->sortedUserHonorIds.push_back(userHonor.honorId);
    }
    std::sort(userData->sortedUserHonorIds.begin(), userData->sortedUserHonorIds.end());

    std::map<std::string, std::set<int>> unitCharacters = {
        { "lightsound", {1, 2, 3, 4} },
        { "idol", {5, 6, 7, 8} },
        { "street", {9, 10, 11, 12} },
        { "themepark", {13, 14, 15, 16} },
        { "schoolrefusal", {17, 18, 19, 20} },
        { "piapro", {21, 22, 23, 24, 25, 26} },
    };

    // 预处理用户哪些角色有终章称号活动加成
    userData->userCharacterFinalChapterHonorEventBonusMap.clear();
    for (const auto& userHonor : userData->userHonors) {
        try {
            auto& honor = masterData->getHonorById(userHonor.honorId);
            if (honor.honorRarity == Enums::HonorRarity::high
            || honor.honorRarity == Enums::HonorRarity::highest) {
                auto start_idx = honor.assetbundleName.find("wl_2nd");
                if (start_idx != std::string::npos) {
                    start_idx += 7;
                    auto end_idx = honor.assetbundleName.find("_cp", start_idx);
                    if (end_idx == std::string::npos)
                        continue;
                    auto unit_name = honor.assetbundleName.substr(start_idx, end_idx - start_idx);
                    auto unit_it = unitCharacters.find(unit_name);
                    if (unit_it == unitCharacters.end())
                        continue;
                    auto chapter_start_idx = end_idx + 3;
                    auto chapter_end_idx = chapter_start_idx;
                    while (
                        chapter_end_idx < honor.assetbundleName.size()
                        && std::isdigit(static_cast<unsigned char>(honor.assetbundleName[chapter_end_idx]))
                    ) {
                        chapter_end_idx++;
                    }
                    if (chapter_end_idx == chapter_start_idx)
                        continue;
                    auto chapterValue = parseDecimalInt(std::string_view(honor.assetbundleName).substr(chapter_start_idx, chapter_end_idx - chapter_start_idx));
                    if (!chapterValue)
                        continue;   // 位数过多溢出int，不可能是有效章节
                    int chapter = *chapterValue;
                    auto& characters = unit_it->second;
                    for (auto& item : masterData->worldBlooms) {
                        // Generated fake WL events use synthetic chapter ordering, so only real WL2
                        // chapters can be used to map a badge to its exact character.
                        if (item.eventId >= 1000
                         || item.eventId == legacyWorldBloom2FinaleEventId
                         || masterData->getWorldBloomEventTurn(item.eventId) != 2)
                            continue;
                        if (characters.count(item.gameCharacterId) && item.chapterNo == chapter) {
                            userData->userCharacterFinalChapterHonorEventBonusMap[item.gameCharacterId] = 50.0;
                            // std::cerr << item.gameCharacterId << " has final chapter honor event bonus" << std::endl;
                        }
                    }
                }
            }
        } catch (const ElementNoFoundError& e) {
            std::cerr << "[warning] honor id " << userHonor.honorId << " appears in user data but not in master data." << std::endl;
        }
    }
}
