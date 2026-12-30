#include "live-score/chart-parser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace {

constexpr int longNoteComboBeat = 8;    // 长条每小节的combo tick数（资源包LiveBundleBuildData）
constexpr int eventLane = 13;
constexpr int categoryFrictionHide = 5;
constexpr int categoryFrictionHideLong = 7;
constexpr int categoryHidden = 13;
constexpr int categorySkip = 14;
constexpr std::size_t maxTimelineEntries = 1000000;
constexpr std::size_t maxFevers = 16;       // 官方谱面只有一次

[[noreturn]] void fail(const std::string& message) {
    throw ChartError(ChartError::parseFailed, "Invalid chart: " + message);
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLowerAlnum(char c) { return isDigit(c) || (c >= 'a' && c <= 'z'); }
bool isAlnum(char c) { return isLowerAlnum(c) || (c >= 'A' && c <= 'Z'); }

std::string_view trim(std::string_view s) {
    constexpr std::string_view spaces = " \t\r\n\v\f";
    auto first = s.find_first_not_of(spaces);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(spaces) - first + 1);
}

bool startsWith(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

// 只接受"[+-]digits[.digits]"，与locale无关
std::optional<float> parseDecimal(std::string_view s) {
    bool negative = false;
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) {
        negative = s[0] == '-';
        s.remove_prefix(1);
    }
    if (s.empty() || s.size() > 64) return std::nullopt;
    double mantissa = 0, scale = 1;
    bool point = false, any = false;
    int significant = 0;
    for (char c : s) {
        if (c == '.') {
            if (point) return std::nullopt;
            point = true;
            continue;
        }
        if (!isDigit(c)) return std::nullopt;
        any = true;
        // 15位有效数字内mantissa与scale都精确，除法只舍入一次；更多的位数对binary32没有意义
        if (significant >= 15) {
            if (!point) mantissa *= 10;
            continue;
        }
        mantissa = mantissa * 10 + (c - '0');
        if (mantissa > 0) ++significant;
        if (point) scale *= 10;
    }
    if (!any || scale > 1e22) return std::nullopt;
    double value = mantissa / scale;
    if (value > std::numeric_limits<float>::max()) return std::nullopt;
    return static_cast<float>(negative ? -value : value);
}

std::optional<int> parseInt(std::string_view s) {
    if (s.empty() || s.size() > 9) return std::nullopt;
    int value = 0;
    for (char c : s) {
        if (!isDigit(c)) return std::nullopt;
        value = value * 10 + (c - '0');
    }
    return value;
}

int noteWidth(char c) {
    if (c >= '1' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'e') return c - 'a' + 10;
    return -1;
}

int noteLane(char c) {
    if (c == 'f') return eventLane;
    if (c == 'e') return -2;
    if (c >= '2' && c <= '9') return c - '2';
    if (c >= 'a' && c <= 'd') return c - 'a' + 8;
    return -1;
}

bool hasJudgment(int category) {
    switch (category) {
        case ChartNoteCategory::tap:
        case ChartNoteCategory::longHead:
        case ChartNoteCategory::connection:
        case ChartNoteCategory::flick:
        case ChartNoteCategory::friction:
        case ChartNoteCategory::frictionLong:
        case ChartNoteCategory::frictionFlick:
        case ChartNoteCategory::comboTick:
            return true;
        default:
            return false;
    }
}

struct NoteInfo {
    int bar;
    float progress;
    int lane;
    int longNo;
    int category;
    bool critical;
};

struct TimelineEntry {      // #TIL00 / #VOLUME的一项，只用于切分tempo段
    int bar;
    int tick;
};

struct TimeSignature {
    int bar;
    float value;
};

struct BpmChange {
    int bar;
    float progress;
    float value;
};

struct ChartEvent {
    int bar;
    float progress;
    int type;               // 0 技能 / 1 FeverBegin / 2 FeverStart
};

struct TempoSegment {
    int bar = 0;
    float progress = 0;
    float time = 0;
    float bpm = 120;
    float timeSignature = 4;
};

struct ParsedNote {
    ChartNote note;
    int bar = 0;
    float progress = 0;
    std::vector<ChartNote> children;
};

class SusParser {
    int ticksPerBeat = 480;
    std::unordered_map<std::string, float> bpmTable;
    std::vector<TimeSignature> timeSignatures;
    std::vector<BpmChange> bpmChanges;
    std::vector<TimelineEntry> highSpeeds;
    std::vector<TimelineEntry> volumes;
    // 位置（小节号+小节内进度，binary32）-> 该位置的note，同一位置按出现顺序
    std::map<float, std::vector<NoteInfo>> noteInfos;
    std::vector<ChartEvent> events;
    std::vector<TempoSegment> segments;
    std::vector<std::pair<int, float>> segmentReach;    // 到第i段为止最靠后的段起点
    std::size_t judgedCount = 0;

public:
    Chart parse(std::string_view text) {
        load(text);
        buildTempo();
        return convert();
    }

private:
    // ---------- 读取 ----------

    void load(std::string_view text) {
        while (true) {
            auto end = text.find('\n');
            loadLine(text.substr(0, end));
            if (end == std::string_view::npos) break;
            text.remove_prefix(end + 1);
        }
    }

    void loadLine(std::string_view raw) {
        if (raw.find('#') == std::string_view::npos) return;
        if (raw.find("#TIL00") != std::string_view::npos) {
            loadTimeline(raw, "#TIL00: ", highSpeeds);
            return;
        }
        if (raw.find("#VOLUME") != std::string_view::npos) {
            loadTimeline(raw, "#VOLUME: ", volumes);
            return;
        }
        auto line = trim(raw);
        if (line.find("#REQUEST") != std::string_view::npos) loadRequest(line);
        if (startsWith(line, "#BPM")) {
            loadBpmDefinition(line.substr(4));
            return;
        }
        loadChannel(line);
    }

    void loadRequest(std::string_view line) {
        constexpr std::string_view key = "ticks_per_beat";
        auto pos = line.find(key);
        if (pos == std::string_view::npos) return;
        auto rest = line.substr(pos + key.size());
        auto value = trim(rest);
        if (value.size() == rest.size()) return;
        std::size_t length = 0;
        while (length < value.size() && isDigit(value[length])) ++length;
        auto ticks = parseInt(value.substr(0, length));
        if (length == 0) return;
        if (!ticks || *ticks <= 0) fail("ticks_per_beat must be positive");
        ticksPerBeat = *ticks;
    }

    void loadBpmDefinition(std::string_view line) {
        std::size_t length = 0;
        while (length < line.size() && isAlnum(line[length])) ++length;
        if (length == 0 || length >= line.size() || line[length] != ':') return;
        auto value = trim(line.substr(length + 1));
        std::size_t digits = 0;
        while (digits < value.size() && (isDigit(value[digits]) || value[digits] == '.')) ++digits;
        if (digits == 0) return;
        auto bpm = parseDecimal(value.substr(0, digits));
        if (!bpm || !(*bpm > 0)) fail("BPM must be a positive number");
        bpmTable[std::string(line.substr(0, length))] = *bpm;
    }

    // 客户端把", "换成\r后逐项匹配"小节'tick:值\r"：每项都必须以\r结尾，
    // 所以CRLF文件的最后一项有效，LF文件的最后一项被丢弃
    void loadTimeline(std::string_view raw, std::string_view header, std::vector<TimelineEntry>& out) {
        std::string body;
        body.reserve(raw.size());
        for (std::size_t i = 0; i < raw.size();) {
            if (raw[i] == '"') {
                ++i;
            } else if (startsWith(raw.substr(i), header)) {
                i += header.size();
            } else if (raw[i] == ',' && i + 1 < raw.size() && raw[i + 1] == ' ') {
                body.push_back('\r');
                i += 2;
            } else {
                body.push_back(raw[i++]);
            }
        }
        out.clear();
        std::string_view rest = body;
        for (auto end = rest.find('\r'); end != std::string_view::npos; end = rest.find('\r')) {
            auto entry = parseTimelineEntry(rest.substr(0, end));
            rest.remove_prefix(end + 1);
            if (!entry) continue;
            if (out.size() >= maxTimelineEntries) fail("too many speed or volume changes");
            out.push_back(*entry);
        }
    }

    static std::optional<TimelineEntry> parseTimelineEntry(std::string_view item) {
        auto quote = item.rfind('\'');
        if (quote == std::string_view::npos) return std::nullopt;
        auto colon = item.find(':', quote);
        if (colon == std::string_view::npos) return std::nullopt;
        std::size_t first = quote;
        while (first > 0 && isDigit(item[first - 1])) --first;
        auto bar = parseInt(item.substr(first, quote - first));
        auto tick = parseInt(item.substr(quote + 1, colon - quote - 1));
        if (!bar || !tick || !parseDecimal(item.substr(colon + 1))) return std::nullopt;
        return TimelineEntry{*bar, *tick};
    }

    // "#" + 三位小节号 + 两到三位通道 + ":" + 数据
    void loadChannel(std::string_view line) {
        if (line.size() < 7 || line[0] != '#') return;
        if (!isDigit(line[1]) || !isDigit(line[2]) || !isDigit(line[3])) return;
        std::size_t colon = 4;
        while (colon < line.size() && colon < 7 && isLowerAlnum(line[colon])) ++colon;
        if (colon < 6 || colon >= line.size() || line[colon] != ':') return;
        int bar = (line[1] - '0') * 100 + (line[2] - '0') * 10 + (line[3] - '0');
        auto channel = line.substr(4, colon - 4);
        auto data = trim(line.substr(colon + 1));
        while (!data.empty() && data.front() == '"') data.remove_prefix(1);
        while (!data.empty() && data.back() == '"') data.remove_suffix(1);

        if (channel == "02") {
            if (data.empty()) return;
            auto value = parseDecimal(data);
            if (!value || !(*value > 0)) fail("time signature must be a positive number");
            timeSignatures.push_back({bar, *value});
            return;
        }
        std::size_t cells = (data.size() + 1) / 2;
        auto progressOf = [cells](std::size_t i) {
            return static_cast<float>(static_cast<double>(i) / static_cast<double>(cells));
        };
        if (channel == "08") {
            for (std::size_t i = 0; i < cells; ++i) {
                auto it = bpmTable.find(std::string(data.substr(i * 2, 2)));
                if (it != bpmTable.end() && data.substr(i * 2, 2) != "00")
                    bpmChanges.push_back({bar, progressOf(i), it->second});
            }
            return;
        }
        int laneType = isDigit(channel[0]) ? channel[0] - '0' : -1;
        // 9x是guide，不参与判定
        if (laneType != 1 && laneType != 3 && laneType != 5) return;
        int lane = noteLane(channel[1]);
        int longNo = -1;
        if (channel.size() == 3) {
            char c = channel[2];
            if (!isDigit(c) && c > 'f') return;
            longNo = isDigit(c) ? c - '0' : c - 'a' + 10;
        }
        for (std::size_t i = 0; i < cells; ++i) {
            auto cell = data.substr(i * 2, 2);
            if (cell.size() < 2 || cell == "00") continue;
            int digit = isDigit(cell[0]) ? cell[0] - '0' : 0;
            loadCell(bar, progressOf(i), laneType, lane, digit, noteWidth(cell[1]), longNo);
        }
    }

    void loadCell(int bar, float progress, int laneType, int lane, int digit, int width, int longNo) {
        if (longNo != -1) {
            if (laneType != 3) return;
            switch (digit) {
                case 1: addNote(bar, progress, lane, width, ChartNoteCategory::longHead, false, longNo); break;
                case 2: addNote(bar, progress, lane, width, ChartNoteCategory::tap, false, longNo); break;
                case 3: addNote(bar, progress, lane, width, ChartNoteCategory::connection, false, longNo); break;
                case 5: addNote(bar, progress, lane, width, categoryHidden, false, longNo); break;
                default: break;
            }
            return;
        }
        if (lane == eventLane) {
            if (laneType == 1 && (digit == 1 || digit == 2)) events.push_back({bar, progress, digit});
            return;
        }
        if (laneType == 1) {
            switch (digit) {
                case 1: addNote(bar, progress, lane, width, ChartNoteCategory::tap, false, -1); break;
                case 2: addNote(bar, progress, lane, width, ChartNoteCategory::tap, true, -1); break;
                case 3: addNote(bar, progress, lane, width, categorySkip, false, -1); break;
                case 4: events.push_back({bar, progress, 0}); break;
                case 5: addNote(bar, progress, lane, width, ChartNoteCategory::friction, false, -1); break;
                case 6: addNote(bar, progress, lane, width, ChartNoteCategory::friction, true, -1); break;
                case 7: addNote(bar, progress, lane, width, categoryFrictionHide, false, -1); break;
                case 8: addNote(bar, progress, lane, width, categoryFrictionHide, true, -1); break;
                default: break;
            }
        } else if (laneType == 5) {
            // 1/3/4是三个方向的Flick，2/5/6是滑条曲线的锚点
            if (digit == 1 || digit == 3 || digit == 4)
                addNote(bar, progress, lane, width, ChartNoteCategory::flick, false, -1);
            else if (digit == 2 || digit == 5 || digit == 6)
                addNote(bar, progress, lane, width, ChartNoteCategory::tap, false, -1);
        }
    }

    static int mergeCategory(int added, int existing) {
        if (added == ChartNoteCategory::longHead && existing == ChartNoteCategory::friction) return ChartNoteCategory::frictionLong;
        if (added == ChartNoteCategory::flick && existing == ChartNoteCategory::friction) return ChartNoteCategory::frictionFlick;
        if (added == ChartNoteCategory::longHead && existing == categoryFrictionHide) return categoryFrictionHideLong;
        return added;
    }

    void addNote(int bar, float progress, int lane, int width, int category, bool critical, int longNo) {
        if (width < 0 || lane < 0 || width + lane >= 13) return;
        auto& group = noteInfos[f32::add(static_cast<float>(bar), progress)];
        // 同一位置同一车道的多个标记合并成一颗note
        for (auto& info : group) {
            if (info.lane != lane) continue;
            if (category != ChartNoteCategory::tap) info.category = mergeCategory(category, info.category);
            if (critical) info.critical = true;
            if (longNo != -1) info.longNo = longNo;
            return;
        }
        group.push_back({bar, progress, lane, longNo, category, critical});
    }

    // ---------- 时刻 ----------

    void buildTempo() {
        std::stable_sort(timeSignatures.begin(), timeSignatures.end(),
            [](const TimeSignature& a, const TimeSignature& b) { return a.bar < b.bar; });
        auto byTick = [](const TimelineEntry& a, const TimelineEntry& b) {
            return std::pair(a.bar, a.tick) < std::pair(b.bar, b.tick);
        };
        std::stable_sort(highSpeeds.begin(), highSpeeds.end(), byTick);
        std::stable_sort(volumes.begin(), volumes.end(), byTick);
        std::stable_sort(bpmChanges.begin(), bpmChanges.end(), [](const BpmChange& a, const BpmChange& b) {
            return std::pair(a.bar, a.progress) < std::pair(b.bar, b.progress);
        });

        enum class Kind { TimeSignature, Timeline, Bpm };
        struct TempoEvent {
            int bar;
            float order;
            Kind kind;
            int tick;
            float value;
        };
        std::vector<TempoEvent> tempoEvents;
        tempoEvents.reserve(timeSignatures.size() + highSpeeds.size() + volumes.size() + bpmChanges.size());
        for (const auto& it : timeSignatures) tempoEvents.push_back({it.bar, -100.0f, Kind::TimeSignature, 0, it.value});
        auto tickProgress = [this](int tick, float timeSignature) {
            return f32::div(f32::div(static_cast<float>(tick), timeSignature), static_cast<float>(ticksPerBeat));
        };
        auto addTimeline = [&](const std::vector<TimelineEntry>& timeline) {
            std::size_t next = 0;
            float signature = timeSignatures.empty() ? 4.0f : timeSignatures.front().value;
            for (const auto& it : timeline) {
                while (next < timeSignatures.size() && timeSignatures[next].bar <= it.bar) signature = timeSignatures[next++].value;
                tempoEvents.push_back({it.bar, tickProgress(it.tick, signature), Kind::Timeline, it.tick, 0});
            }
        };
        addTimeline(highSpeeds);
        addTimeline(volumes);
        for (const auto& it : bpmChanges) tempoEvents.push_back({it.bar, it.progress, Kind::Bpm, 0, it.value});
        std::stable_sort(tempoEvents.begin(), tempoEvents.end(), [](const TempoEvent& a, const TempoEvent& b) {
            return std::pair(a.bar, a.order) < std::pair(b.bar, b.order);
        });
        if (tempoEvents.empty()) fail("no BPM or time signature");

        // 每个事件开一段；同一位置的旧段被新段替换
        TempoSegment state{};
        std::vector<bool> replaced;
        std::unordered_map<float, std::size_t> inBar;
        int currentBar = -1;
        for (const auto& event : tempoEvents) {
            state.bar = event.bar;
            if (event.kind == Kind::TimeSignature) {
                state.progress = 0;
                state.timeSignature = event.value;
            } else if (event.kind == Kind::Timeline) {
                state.progress = tickProgress(event.tick, state.timeSignature);
            } else {
                state.progress = event.order;
                state.bpm = event.value;
            }
            if (event.bar != currentBar) {
                inBar.clear();
                currentBar = event.bar;
            }
            auto [it, inserted] = inBar.try_emplace(state.progress, segments.size());
            if (!inserted) {
                replaced[it->second] = true;
                it->second = segments.size();
            }
            segments.push_back(state);
            replaced.push_back(false);
        }
        std::size_t kept = 0;
        for (std::size_t i = 0; i < segments.size(); ++i)
            if (!replaced[i]) segments[kept++] = segments[i];
        segments.resize(kept);

        auto secondsPerBar = [](const TempoSegment& s) { return f32::div(f32::mul(s.timeSignature, 60.0f), s.bpm); };
        auto& first = segments.front();
        float firstBar = secondsPerBar(first);
        first.time = f32::add(f32::mul(firstBar, static_cast<float>(first.bar)), f32::mul(first.progress, firstBar));
        for (std::size_t i = 1; i < segments.size(); ++i) {
            const auto& previous = segments[i - 1];
            float bar = secondsPerBar(previous);
            float bars = f32::mul(bar, static_cast<float>(segments[i].bar - previous.bar));
            float part = f32::mul(f32::sub(segments[i].progress, previous.progress), bar);
            segments[i].time = f32::add(previous.time, f32::add(bars, part));
        }
        segmentReach.reserve(segments.size());
        for (const auto& segment : segments) {
            std::pair<int, float> position{segment.bar, segment.progress};
            segmentReach.push_back(segmentReach.empty() ? position : std::max(segmentReach.back(), position));
        }
    }

    float timeAt(int bar, float progress) const {
        // 第一个起点不早于该位置的段的前一段
        auto next = std::lower_bound(segmentReach.begin() + 1, segmentReach.end(), std::pair<int, float>{bar, progress});
        const auto& segment = segments[static_cast<std::size_t>(next - segmentReach.begin()) - 1];
        float secondsPerBar = f32::div(f32::mul(60.0f, segment.timeSignature), segment.bpm);
        float barTime = f32::add(segment.time, f32::mul(secondsPerBar, static_cast<float>(bar - segment.bar)));
        float time = f32::add(f32::mul(f32::sub(progress, segment.progress), secondsPerBar), barTime);
        if (!std::isfinite(time)) fail("note time is out of range");
        return time;
    }

    // ---------- note ----------

    void countJudged() {
        if (++judgedCount > MAX_CHART_NOTES) fail("more than " + std::to_string(MAX_CHART_NOTES) + " notes");
    }

    void addComboTicks(ParsedNote& head, int endBar, float endProgress) {
        auto ticks = [](float progress) { return static_cast<double>(progress) * longNoteComboBeat; };
        int first = head.bar * longNoteComboBeat + static_cast<int>(std::floor(ticks(head.progress))) + 1;
        int last = endBar * longNoteComboBeat + static_cast<int>(std::ceil(ticks(endProgress))) - 1;
        for (int tick = first; tick <= last; ++tick) {
            int bar = tick / longNoteComboBeat;
            float progress = static_cast<float>(tick % longNoteComboBeat) / longNoteComboBeat;
            countJudged();
            head.children.push_back({
                timeAt(bar, progress), static_cast<std::uint8_t>(ChartNoteCategory::comboTick), head.note.critical, true
            });
        }
    }

    Chart convert() {
        std::vector<ParsedNote> parsed;
        std::array<std::optional<std::size_t>, 16> openLong{};
        for (const auto& [position, group] : noteInfos) {
            for (const auto& info : group) {
                if (info.category == categorySkip) continue;
                ParsedNote item{};
                item.note = {timeAt(info.bar, info.progress), static_cast<std::uint8_t>(info.category), info.critical, false};
                item.bar = info.bar;
                item.progress = info.progress;
                if (hasJudgment(info.category)) countJudged();
                auto* open = info.longNo >= 0 ? &openLong[static_cast<std::size_t>(info.longNo)] : nullptr;
                ParsedNote* head = open && open->has_value() ? &parsed[**open] : nullptr;

                switch (info.category) {
                    case ChartNoteCategory::connection:
                    case categoryHidden:
                        // 找不到长条头的中继被客户端丢弃；中继是否critical只看长条头
                        if (!head) continue;
                        item.note.critical = head->note.critical;
                        item.note.hasParent = true;
                        head->children.push_back(item.note);
                        continue;
                    case ChartNoteCategory::longHead:
                    case ChartNoteCategory::frictionLong:
                    case categoryFrictionHideLong:
                        if (open) *open = parsed.size();
                        break;
                    default:
                        if (!head) break;
                        item.note.critical = item.note.critical || head->note.critical;
                        item.note.hasParent = true;
                        addComboTicks(*head, info.bar, info.progress);
                        head->children.push_back(item.note);
                        open->reset();
                        continue;
                }
                parsed.push_back(std::move(item));
            }
        }

        // 同一时刻：先按顶层note的先后，再按长条内的先后
        std::stable_sort(parsed.begin(), parsed.end(),
            [](const ParsedNote& a, const ParsedNote& b) { return a.note.time < b.note.time; });
        Chart chart{};
        for (const auto& item : parsed) {
            if (hasJudgment(item.note.category)) chart.notes.push_back(item.note);
            for (const auto& child : item.children)
                if (hasJudgment(child.category)) chart.notes.push_back(child);
        }
        if (chart.notes.empty()) fail("no judgeable notes");
        std::stable_sort(chart.notes.begin(), chart.notes.end(),
            [](const ChartNote& a, const ChartNote& b) { return a.time < b.time; });

        for (const auto& event : events)
            if (event.type == 0) chart.skillTimes.push_back(timeAt(event.bar, event.progress));
        std::sort(chart.skillTimes.begin(), chart.skillTimes.end());
        chart.skillTimes.erase(std::unique(chart.skillTimes.begin(), chart.skillTimes.end()), chart.skillTimes.end());
        if (chart.skillTimes.empty()) fail("no skill events");
        chart.fevers = feverWindows(chart.notes);
        return chart;
    }

    std::vector<ChartFever> feverWindows(const std::vector<ChartNote>& notes) const {
        std::vector<std::pair<float, int>> feverEvents;
        for (const auto& event : events)
            if (event.type != 0) feverEvents.emplace_back(timeAt(event.bar, event.progress), event.type);
        std::stable_sort(feverEvents.begin(), feverEvents.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<ChartFever> fevers;
        bool begun = false;     // FeverStart必须有配对的FeverBegin
        for (const auto& [time, type] : feverEvents) {
            if (type == 1) {
                begun = true;
                continue;
            }
            if (!begun) continue;
            begun = false;
            if (fevers.size() >= maxFevers) fail("too many Fever sections");
            auto first = std::lower_bound(notes.begin(), notes.end(), time,
                [](const ChartNote& note, float t) { return note.time < t; });
            auto index = static_cast<std::size_t>(first - notes.begin()) + std::max<std::size_t>(1, notes.size() / 10) - 1;
            fevers.push_back({time, notes[std::min(index, notes.size() - 1)].time});
        }
        return fevers;
    }
};

} // namespace

float ChartNote::weight() const {
    switch (category) {
        case ChartNoteCategory::tap:
        case ChartNoteCategory::longHead:
            return critical ? 20.0f : 10.0f;
        case ChartNoteCategory::flick:
        case ChartNoteCategory::frictionFlick:
            return critical ? 30.0f : 10.0f;
        case ChartNoteCategory::connection:
        case ChartNoteCategory::friction:
        case ChartNoteCategory::frictionLong:
            return critical ? 2.0f : 1.0f;
        case ChartNoteCategory::comboTick:
            return 1.0f;
        default:
            return 0.0f;
    }
}

Chart parseSusChart(std::string_view text) {
    if (text.size() > MAX_CHART_BYTES)
        fail("larger than " + std::to_string(MAX_CHART_BYTES / (1024 * 1024)) + " MiB");
    return SusParser{}.parse(text);
}
