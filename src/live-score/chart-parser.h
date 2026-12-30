#ifndef CHART_PARSER_H
#define CHART_PARSER_H

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// 单步binary32运算：先用double算一步再收窄。两个float的加减乘除在double里不会产生
// 二次舍入误差，结果与float运算逐位相同；每步之间都有收窄，编译器无法合并成FMA，
// 因此各平台、各编译选项下的结果一致。
namespace f32 {
    inline float add(float a, float b) { return static_cast<float>(static_cast<double>(a) + static_cast<double>(b)); }
    inline float sub(float a, float b) { return static_cast<float>(static_cast<double>(a) - static_cast<double>(b)); }
    inline float mul(float a, float b) { return static_cast<float>(static_cast<double>(a) * static_cast<double>(b)); }
    inline float div(float a, float b) { return static_cast<float>(static_cast<double>(a) / static_cast<double>(b)); }
}

// 客户端的NoteCategory，只列出参与判定的类别
namespace ChartNoteCategory {
    constexpr int tap = 0;
    constexpr int longHead = 1;
    constexpr int connection = 2;
    constexpr int flick = 3;
    constexpr int friction = 4;
    constexpr int frictionLong = 6;
    constexpr int frictionFlick = 8;
    constexpr int comboTick = 12;
}

// 谱面无法使用；code是写进结果的固定代码
class ChartError : public std::invalid_argument {
public:
    static constexpr const char* parseFailed = "parse_failed";
    static constexpr const char* musicNotFound = "music_not_found";
    static constexpr const char* noteCountMismatch = "note_count_mismatch";

    ChartError(const char* code, const std::string& message) : std::invalid_argument(message), errorCode(code) {}
    const char* code() const noexcept { return this->errorCode; }

private:
    const char* errorCode;
};

struct ChartNote {
    float time = 0;
    std::uint8_t category = 0;
    bool critical = false;
    bool hasParent = false;     // 长条的尾、中继或combo tick

    float weight() const;
};

struct ChartFever {
    float start = 0;
    float end = 0;              // 不含；为Fever开始后第max(1, note数/10)颗note的时刻
};

struct Chart {
    std::vector<ChartNote> notes;   // 可判定的note，按结算顺序；下标+1即combo
    std::vector<float> skillTimes;  // 技能事件时刻，升序去重
    std::vector<ChartFever> fevers;
};

// 官方谱面最大约2.7MB
constexpr std::size_t MAX_CHART_BYTES = 16 * 1024 * 1024;
constexpr std::size_t MAX_CHART_NOTES = 200000;

/**
 * 解析官方SUS谱面，时刻按客户端的binary32步骤计算。
 * 格式错误、没有可判定的note或没有技能事件时抛ChartError。
 */
Chart parseSusChart(std::string_view text);

#endif // CHART_PARSER_H
