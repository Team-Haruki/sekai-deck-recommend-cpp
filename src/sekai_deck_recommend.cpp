#include "deck-recommend/event-deck-recommend.h"
#include "deck-recommend/challenge-live-deck-recommend.h"
#include "deck-recommend/mysekai-deck-recommend.h"
#include "area-item-recommend/area-item-recommend.h"
#include "data-provider/static-data.h"
#include "live-score/live-exact-calculator.h"
#include "music-recommend/music-recommend.h"

#include <iostream>
#include <algorithm>
#include <shared_mutex>

#include "common/parallel-utils.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <tuple>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
namespace py = pybind11;


// 初始化静态数据路径
void init_data_path(const std::string& path) {
    setStaticDataDir(path);
}


static const std::map<std::string, Region> REGION_ENUM_MAP = {
    {"jp", Region::JP},
    {"tw", Region::TW},
    {"en", Region::EN},
    {"kr", Region::KR},
    {"cn", Region::CN},
};

static const std::string DEFAULT_TARGET = "score";
static const std::set<std::string> VALID_TARGETS = {
    "score",
    "skill",
    "power",
    "bonus",
};

static const std::string DEFAULT_ALGORITHM = "ga";
static const std::set<std::string> VALID_ALGORITHMS = {
    "sa",
    "dfs",
    "ga",
    "dfs_ga",
    "rl",
    "xbb",
};

static const std::set<std::string> VALID_MUSIC_DIFFS = {
    "easy",
    "normal",
    "hard",
    "expert",
    "master",
    "append"
};
static const std::set<std::string> VALID_LIVE_TYPES = {
    "multi",
    "solo",
    "challenge",
    "cheerful",
    "auto",
    "mysekai",
    "challenge_auto",
};
static const std::set<std::string> VALID_RARITY_TYPES = {
    "rarity_4",
    "rarity_birthday",
    "rarity_3",
    "rarity_2",
    "rarity_1"
};
static const std::set<std::string> VALID_UNIT_TYPES = {
    "light_sound",
    "idol",
    "street",
    "theme_park",
    "school_refusal",
    "piapro",
};
static const std::set<std::string> VALID_EVENT_ATTRS = {
    "mysterious",
    "cool",
    "pure",
    "cute",
    "happy",
};
static const std::set<std::string> VALID_EVENT_TYPES = {
    "marathon",
    "cheerful_carnival",
    "world_bloom",
};

static const std::string DEFAULT_SKILL_REFERENCE_CHOOSE_STRATEGY = "average";
static const std::set<std::string> VALID_SKILL_REFERENCE_CHOOSE_STRATEGIES = {
    "average",
    "max",
    "min",
};

static const std::string DEFAULT_MULTI_UNIT_BONUS_EVALUATION = "by_deck";
static const std::set<std::string> VALID_MULTI_UNIT_BONUS_EVALUATIONS = {
    "by_deck",
    "force_on",
    "force_off",
};

static MultiUnitBonusEvaluation parse_multi_unit_bonus_evaluation(const std::optional<std::string>& value) {
    std::string s = value.value_or(DEFAULT_MULTI_UNIT_BONUS_EVALUATION);
    if (!VALID_MULTI_UNIT_BONUS_EVALUATIONS.count(s))
        throw std::invalid_argument("Invalid multi unit bonus evaluation: " + s);
    if (s == "force_on") return MultiUnitBonusEvaluation::ForceOn;
    if (s == "force_off") return MultiUnitBonusEvaluation::ForceOff;
    return MultiUnitBonusEvaluation::ByDeck;
}

static const std::string DEFAULT_SKILL_ORDER_CHOOSE_STRATEGY = "average";
static const std::set<std::string> VALID_SKILL_ORDER_CHOOSE_STRATEGIES = {
    "average",
    "max",
    "min",
    "specific",
};

// 输入规模与数值上限（与wasm绑定保持一致）。本地基准：用户数据套件约16 MiB、
// 引擎读取的最大masterdata文件cards.json约36 MiB、music metas约2.3 MiB，均留10倍以上余量
static constexpr std::size_t MAX_USER_DATA_BYTES = std::size_t(256) << 20;
static constexpr std::size_t MAX_MASTER_DATA_FILE_BYTES = std::size_t(512) << 20;
static constexpr std::size_t MAX_MUSIC_METAS_BYTES = std::size_t(256) << 20;
static constexpr std::size_t MAX_MUSIC_SCORE_BYTES = std::size_t(64) << 20;
// limit会被引擎乘以最多8倍用于种子/候选池，且结果全部常驻内存
static constexpr int MAX_RECOMMEND_LIMIT = 10000;
// 默认种群10000；种群与子代各占一份内存
static constexpr int MAX_GA_POP_SIZE = 1000000;
// 加成百分比，引擎内部会乘2
static constexpr int MAX_TARGET_BONUS = 100000;
// 综合力/实效上限：避免live分数换算为int时溢出
static constexpr int MAX_DECK_POWER = 10000000;
static constexpr int MAX_PLAY_LEVEL = 100;
static constexpr int MAX_SKILL_SCORE_UP = 1000;
static constexpr int MAX_SKILL_LIFE_RECOVERY = 10000;
static constexpr double MAX_BONUS_RATE = 100000.0;

static void check_input_size(std::size_t size, std::size_t limit, const std::string& what) {
    if (size > limit)
        throw std::invalid_argument(what + " is too large: " + std::to_string(size)
            + " bytes (limit " + std::to_string(limit) + " bytes).");
}

// 文件不存在等情况交给后续加载报错，这里只拦截超大文件
static void check_file_size(const std::string& path, std::size_t limit, const std::string& what) {
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    if (!ec)
        check_input_size(static_cast<std::size_t>(size), limit, what + " " + path);
}

static void check_master_data_dir_sizes(const std::string& baseDir) {
    std::error_code ec;
    std::filesystem::directory_iterator it(baseDir, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".json")
            continue;
        std::error_code sizeEc;
        auto size = it->file_size(sizeEc);
        if (!sizeEc)
            check_input_size(static_cast<std::size_t>(size), MAX_MASTER_DATA_FILE_BYTES,
                "master data file " + it->path().string());
    }
}

static void check_finite(double value, const std::string& name) {
    if (!std::isfinite(value))
        throw std::invalid_argument("Invalid " + name + ": must be a finite number.");
}

static void check_int_range(long long value, long long lo, long long hi, const std::string& name) {
    if (value < lo || value > hi)
        throw std::invalid_argument("Invalid " + name + ": " + std::to_string(value)
            + " (must be between " + std::to_string(lo) + " and " + std::to_string(hi) + ").");
}

static void check_double_range(double value, double lo, double hi, const std::string& name) {
    check_finite(value, name);
    if (value < lo || value > hi)
        throw std::invalid_argument("Invalid " + name + ": " + std::to_string(value)
            + " (must be between " + std::to_string(lo) + " and " + std::to_string(hi) + ").");
}

// 用户数据缓存
struct PyUserData {
    std::shared_ptr<UserData> user_data;

    // 先解析到新对象，成功后再替换，失败时保留原先已加载的数据
    void load_from_file(const std::string& path) {
        check_file_size(path, MAX_USER_DATA_BYTES, "user data file");
        auto loaded = std::make_shared<UserData>();
        loaded->loadFromFile(path);
        user_data = std::move(loaded);
    }

    void load_from_bytes(const std::string& bytes) {
        check_input_size(bytes.size(), MAX_USER_DATA_BYTES, "user data");
        auto loaded = std::make_shared<UserData>();
        loaded->loadFromString(bytes);
        user_data = std::move(loaded);
    }
};

// python传入的card config
struct PyCardConfig {
    std::optional<bool> disable;
    std::optional<bool> level_max;
    std::optional<bool> episode_read;
    std::optional<bool> master_max;
    std::optional<bool> skill_max;
    std::optional<bool> canvas;
    std::optional<int> level;
    std::optional<int> skill_level;
    std::optional<int> master_rank;
    std::optional<int> episode_read_count;

    py::dict to_dict() const {
        py::dict result;
        if (disable.has_value())        result["disable"] = disable.value();
        if (level_max.has_value())      result["level_max"] = level_max.value();
        if (episode_read.has_value())   result["episode_read"] = episode_read.value();
        if (master_max.has_value())     result["master_max"] = master_max.value();
        if (skill_max.has_value())      result["skill_max"] = skill_max.value();
        if (canvas.has_value())         result["canvas"] = canvas.value();
        if (level.has_value())          result["level"] = level.value();
        if (skill_level.has_value())    result["skill_level"] = skill_level.value();
        if (master_rank.has_value())    result["master_rank"] = master_rank.value();
        if (episode_read_count.has_value()) result["episode_read_count"] = episode_read_count.value();
        return result;
    }
    static PyCardConfig from_dict(const py::dict& dict) {
        PyCardConfig config;
        if (dict.contains("disable"))        config.disable = dict["disable"].cast<bool>();
        if (dict.contains("level_max"))      config.level_max = dict["level_max"].cast<bool>();
        if (dict.contains("episode_read"))   config.episode_read = dict["episode_read"].cast<bool>();
        if (dict.contains("master_max"))     config.master_max = dict["master_max"].cast<bool>();
        if (dict.contains("skill_max"))      config.skill_max = dict["skill_max"].cast<bool>();
        if (dict.contains("canvas"))         config.canvas = dict["canvas"].cast<bool>();
        if (dict.contains("level"))          config.level = dict["level"].cast<int>();
        if (dict.contains("skill_level"))    config.skill_level = dict["skill_level"].cast<int>();
        if (dict.contains("master_rank"))    config.master_rank = dict["master_rank"].cast<int>();
        if (dict.contains("episode_read_count")) config.episode_read_count = dict["episode_read_count"].cast<int>();
        return config;
    }
};

// python传入的单独card config
struct PySingleCardConfig {
    int card_id;
    std::optional<bool> disable;
    std::optional<bool> level_max;
    std::optional<bool> episode_read;
    std::optional<bool> master_max;
    std::optional<bool> skill_max;
    std::optional<bool> canvas;
    std::optional<int> level;
    std::optional<int> skill_level;
    std::optional<int> master_rank;
    std::optional<int> episode_read_count;

    py::dict to_dict() const {
        py::dict result;
        result["card_id"] = card_id;
        if (disable.has_value())        result["disable"] = disable.value();
        if (level_max.has_value())      result["level_max"] = level_max.value();
        if (episode_read.has_value())   result["episode_read"] = episode_read.value();
        if (master_max.has_value())     result["master_max"] = master_max.value();
        if (skill_max.has_value())      result["skill_max"] = skill_max.value();
        if (canvas.has_value())         result["canvas"] = canvas.value();
        if (level.has_value())          result["level"] = level.value();
        if (skill_level.has_value())    result["skill_level"] = skill_level.value();
        if (master_rank.has_value())    result["master_rank"] = master_rank.value();
        if (episode_read_count.has_value()) result["episode_read_count"] = episode_read_count.value();
        return result;
    }
    static PySingleCardConfig from_dict(const py::dict& dict) {
        PySingleCardConfig config;
        config.card_id = dict["card_id"].cast<int>();
        if (dict.contains("disable"))        config.disable = dict["disable"].cast<bool>();
        if (dict.contains("level_max"))      config.level_max = dict["level_max"].cast<bool>();
        if (dict.contains("episode_read"))   config.episode_read = dict["episode_read"].cast<bool>();
        if (dict.contains("master_max"))     config.master_max = dict["master_max"].cast<bool>();
        if (dict.contains("skill_max"))      config.skill_max = dict["skill_max"].cast<bool>();
        if (dict.contains("canvas"))         config.canvas = dict["canvas"].cast<bool>();
        if (dict.contains("level"))          config.level = dict["level"].cast<int>();
        if (dict.contains("skill_level"))    config.skill_level = dict["skill_level"].cast<int>();
        if (dict.contains("master_rank"))    config.master_rank = dict["master_rank"].cast<int>();
        if (dict.contains("episode_read_count")) config.episode_read_count = dict["episode_read_count"].cast<int>();
        return config;
    }
};

static void apply_py_card_config(CardConfig& dst, const PyCardConfig& src) {
    if (src.disable.has_value())
        dst.disable = src.disable.value();
    if (src.level_max.has_value())
        dst.rankMax = src.level_max.value();
    if (src.episode_read.has_value())
        dst.episodeRead = src.episode_read.value();
    if (src.master_max.has_value())
        dst.masterMax = src.master_max.value();
    if (src.skill_max.has_value())
        dst.skillMax = src.skill_max.value();
    if (src.canvas.has_value())
        dst.canvas = src.canvas.value();
    if (src.level.has_value())
        dst.level = src.level.value();
    if (src.skill_level.has_value())
        dst.skillLevel = src.skill_level.value();
    if (src.master_rank.has_value())
        dst.masterRank = src.master_rank.value();
    if (src.episode_read_count.has_value())
        dst.episodeReadCount = src.episode_read_count.value();
}

static void apply_py_card_config(CardConfig& dst, const PySingleCardConfig& src) {
    if (src.disable.has_value())
        dst.disable = src.disable.value();
    if (src.level_max.has_value())
        dst.rankMax = src.level_max.value();
    if (src.episode_read.has_value())
        dst.episodeRead = src.episode_read.value();
    if (src.master_max.has_value())
        dst.masterMax = src.master_max.value();
    if (src.skill_max.has_value())
        dst.skillMax = src.skill_max.value();
    if (src.canvas.has_value())
        dst.canvas = src.canvas.value();
    if (src.level.has_value())
        dst.level = src.level.value();
    if (src.skill_level.has_value())
        dst.skillLevel = src.skill_level.value();
    if (src.master_rank.has_value())
        dst.masterRank = src.master_rank.value();
    if (src.episode_read_count.has_value())
        dst.episodeReadCount = src.episode_read_count.value();
}

// python传入的模拟退火兼容参数
struct PySaOptions {
    std::optional<int> run_num;
    std::optional<int> seed;
    std::optional<int> max_iter;
    std::optional<int> max_no_improve_iter;
    std::optional<int> time_limit_ms;
    std::optional<double> start_temprature;
    std::optional<double> cooling_rate;
    std::optional<bool> debug;

    py::dict to_dict() const {
        py::dict result;
        if (run_num.has_value())                result["run_num"] = run_num.value();
        if (seed.has_value())                   result["seed"] = seed.value();
        if (max_iter.has_value())               result["max_iter"] = max_iter.value();
        if (max_no_improve_iter.has_value())    result["max_no_improve_iter"] = max_no_improve_iter.value();
        if (time_limit_ms.has_value())          result["time_limit_ms"] = time_limit_ms.value();
        if (start_temprature.has_value())       result["start_temprature"] = start_temprature.value();
        if (cooling_rate.has_value())           result["cooling_rate"] = cooling_rate.value();
        if (debug.has_value())                  result["debug"] = debug.value();
        return result;
    }
    static PySaOptions from_dict(const py::dict& dict) {
        PySaOptions options;
        if (dict.contains("run_num"))                options.run_num = dict["run_num"].cast<int>();
        if (dict.contains("seed"))                   options.seed = dict["seed"].cast<int>();
        if (dict.contains("max_iter"))               options.max_iter = dict["max_iter"].cast<int>();
        if (dict.contains("max_no_improve_iter"))    options.max_no_improve_iter = dict["max_no_improve_iter"].cast<int>();
        if (dict.contains("time_limit_ms"))          options.time_limit_ms = dict["time_limit_ms"].cast<int>();
        if (dict.contains("start_temprature"))       options.start_temprature = dict["start_temprature"].cast<double>();
        if (dict.contains("cooling_rate"))           options.cooling_rate = dict["cooling_rate"].cast<double>();
        if (dict.contains("debug"))                  options.debug = dict["debug"].cast<bool>();
        return options;
    }
};

// python传入的遗传算法参数
struct PyGaOptions {
    std::optional<int> seed;
    std::optional<bool> debug;
    std::optional<int> max_iter;
    std::optional<int> max_no_improve_iter;
    std::optional<int> pop_size;
    std::optional<int> parent_size;
    std::optional<int> elite_size;
    std::optional<double> crossover_rate;
    std::optional<double> base_mutation_rate;
    std::optional<double> no_improve_iter_to_mutation_rate;

    py::dict to_dict() const {
        py::dict result;
        if (seed.has_value())                        result["seed"] = seed.value();
        if (debug.has_value())                       result["debug"] = debug.value();
        if (max_iter.has_value())                    result["max_iter"] = max_iter.value();
        if (max_no_improve_iter.has_value())         result["max_no_improve_iter"] = max_no_improve_iter.value();
        if (pop_size.has_value())                    result["pop_size"] = pop_size.value();
        if (parent_size.has_value())                 result["parent_size"] = parent_size.value();
        if (elite_size.has_value())                  result["elite_size"] = elite_size.value();
        if (crossover_rate.has_value())              result["crossover_rate"] = crossover_rate.value();
        if (base_mutation_rate.has_value())          result["base_mutation_rate"] = base_mutation_rate.value();
        if (no_improve_iter_to_mutation_rate.has_value())
            result["no_improve_iter_to_mutation_rate"] = no_improve_iter_to_mutation_rate.value();
        return result;
    }
    static PyGaOptions from_dict(const py::dict& dict) {
        PyGaOptions options;
        if (dict.contains("seed"))                        options.seed = dict["seed"].cast<int>();
        if (dict.contains("debug"))                       options.debug = dict["debug"].cast<bool>();
        if (dict.contains("max_iter"))                    options.max_iter = dict["max_iter"].cast<int>();
        if (dict.contains("max_no_improve_iter"))         options.max_no_improve_iter = dict["max_no_improve_iter"].cast<int>();
        if (dict.contains("pop_size"))                    options.pop_size = dict["pop_size"].cast<int>();
        if (dict.contains("parent_size"))                 options.parent_size = dict["parent_size"].cast<int>();
        if (dict.contains("elite_size"))                  options.elite_size = dict["elite_size"].cast<int>();
        if (dict.contains("crossover_rate"))              options.crossover_rate = dict["crossover_rate"].cast<double>();
        if (dict.contains("base_mutation_rate"))          options.base_mutation_rate = dict["base_mutation_rate"].cast<double>();
        if (dict.contains("no_improve_iter_to_mutation_rate"))
            options.no_improve_iter_to_mutation_rate = dict["no_improve_iter_to_mutation_rate"].cast<double>();
        return options;
    }
};

// python传入的微操参数
struct PyMicroOptions {
    std::optional<bool> enabled;
    std::optional<double> fps;
    std::optional<double> hit_sigma_ms;
    std::optional<double> hit_bias_ms;
    std::optional<double> success_rate;

    py::dict to_dict() const {
        py::dict result;
        if (enabled.has_value())        result["enabled"] = enabled.value();
        if (fps.has_value())            result["fps"] = fps.value();
        if (hit_sigma_ms.has_value())   result["hit_sigma_ms"] = hit_sigma_ms.value();
        if (hit_bias_ms.has_value())    result["hit_bias_ms"] = hit_bias_ms.value();
        if (success_rate.has_value())   result["success_rate"] = success_rate.value();
        return result;
    }
    static PyMicroOptions from_dict(const py::dict& dict) {
        PyMicroOptions options;
        if (dict.contains("enabled"))       options.enabled = dict["enabled"].cast<std::optional<bool>>();
        if (dict.contains("fps"))           options.fps = dict["fps"].cast<std::optional<double>>();
        if (dict.contains("hit_sigma_ms"))  options.hit_sigma_ms = dict["hit_sigma_ms"].cast<std::optional<double>>();
        if (dict.contains("hit_bias_ms"))   options.hit_bias_ms = dict["hit_bias_ms"].cast<std::optional<double>>();
        if (dict.contains("success_rate"))  options.success_rate = dict["success_rate"].cast<std::optional<double>>();
        return options;
    }
};

// python传入的推荐参数
struct PyDeckRecommendOptions {
    std::optional<std::string> target;
    std::optional<std::string> algorithm;
    std::optional<std::string> region;
    std::optional<std::string> user_data_file_path;
    std::optional<std::string> user_data_str;
    std::optional<PyUserData> user_data;
    std::optional<std::string> live_type;
    std::optional<int> music_id;
    std::optional<std::string> music_diff;
    std::optional<int> event_id;
    std::optional<std::string> event_me_unit;
    std::optional<std::string> event_attr;
    std::optional<std::string> event_unit;
    std::optional<std::string> event_type;
    std::optional<int> world_bloom_event_turn;
    std::optional<int> world_bloom_finale_turn;
    std::optional<int> world_bloom_character_id;
    std::optional<int> challenge_live_character_id;
    std::optional<int> limit;
    std::optional<int> member;
    std::optional<int> timeout_ms;
    std::optional<PyCardConfig> rarity_1_config;
    std::optional<PyCardConfig> rarity_2_config;
    std::optional<PyCardConfig> rarity_3_config;
    std::optional<PyCardConfig> rarity_birthday_config;
    std::optional<PyCardConfig> rarity_4_config;
    std::optional<std::vector<PySingleCardConfig>> single_card_configs;
    std::optional<bool> support_master_max;
    std::optional<bool> support_skill_max;
    std::optional<bool> filter_other_unit;
    std::optional<std::vector<int>> fixed_cards;
    std::optional<std::vector<int>> fixed_characters;
    std::optional<int> forcedLeaderCharacterId;
    std::optional<std::vector<int>> target_bonus_list;
    std::optional<std::vector<int>> custom_bonus_character_ids;
    std::optional<std::string> custom_bonus_attr;
    std::optional<std::unordered_map<int, std::string>> custom_bonus_character_support_units;
    std::optional<std::string> skill_reference_choose_strategy;
    std::optional<bool> keep_after_training_state;
    std::optional<std::string> multi_unit_bonus_evaluation;
    std::optional<int> multi_live_teammate_score_up;
    std::optional<int> multi_live_teammate_power;
    std::optional<bool> best_skill_as_leader;
    std::optional<double> multi_live_score_up_lower_bound;
    std::optional<std::string> skill_order_choose_strategy;
    std::optional<std::vector<int>> specific_skill_order;
    std::optional<std::string> music_chart;
    std::optional<PyMicroOptions> micro_options;
    std::optional<PySaOptions> sa_options;
    std::optional<PyGaOptions> ga_options;

    py::dict to_dict() const {
        if (user_data.has_value()) 
            throw std::runtime_error("Cannot be converted to dict when user_data is set.");
        py::dict result;
        if (target.has_value())                result["target"] = target.value();
        if (algorithm.has_value())             result["algorithm"] = algorithm.value();
        if (region.has_value())                result["region"] = region.value();
        if (user_data_file_path.has_value())   result["user_data_file_path"] = user_data_file_path.value();
        if (user_data_str.has_value())         result["user_data_str"] = user_data_str.value();       
        if (live_type.has_value())             result["live_type"] = live_type.value();
        if (music_id.has_value())              result["music_id"] = music_id.value();
        if (music_diff.has_value())            result["music_diff"] = music_diff.value();
        if (event_id.has_value())              result["event_id"] = event_id.value();
        if (event_me_unit.has_value())         result["event_me_unit"] = event_me_unit.value();
        if (event_attr.has_value())            result["event_attr"] = event_attr.value();
        if (event_unit.has_value())            result["event_unit"] = event_unit.value();
        if (event_type.has_value())            result["event_type"] = event_type.value();
        if (world_bloom_event_turn.has_value())
            result["world_bloom_event_turn"] = world_bloom_event_turn.value();
        if (world_bloom_finale_turn.has_value())
            result["world_bloom_finale_turn"] = world_bloom_finale_turn.value();
        if (world_bloom_character_id.has_value())
            result["world_bloom_character_id"] = world_bloom_character_id.value();
        if (challenge_live_character_id.has_value())
            result["challenge_live_character_id"] = challenge_live_character_id.value();
        if (limit.has_value())                 result["limit"] = limit.value();
        if (member.has_value())                result["member"] = member.value();
        if (timeout_ms.has_value())            result["timeout_ms"] = timeout_ms.value();
        if (rarity_1_config.has_value())
            result["rarity_1_config"] = rarity_1_config->to_dict();
        if (rarity_2_config.has_value())
            result["rarity_2_config"] = rarity_2_config->to_dict();
        if (rarity_3_config.has_value())
            result["rarity_3_config"] = rarity_3_config->to_dict();
        if (rarity_birthday_config.has_value())
            result["rarity_birthday_config"] = rarity_birthday_config->to_dict();
        if (rarity_4_config.has_value())
            result["rarity_4_config"] = rarity_4_config->to_dict();
        if (single_card_configs.has_value()) {
            py::list configs;
            for (const auto& config : single_card_configs.value()) 
                configs.append(config.to_dict());
            result["single_card_configs"] = configs;
        }
        if (support_master_max.has_value())
            result["support_master_max"] = support_master_max.value();
        if (support_skill_max.has_value())
            result["support_skill_max"] = support_skill_max.value();
        if (filter_other_unit.has_value())
            result["filter_other_unit"] = filter_other_unit.value();
        if (fixed_cards.has_value())
            result["fixed_cards"] = fixed_cards.value();
        if (fixed_characters.has_value())
            result["fixed_characters"] = fixed_characters.value();
        if (forcedLeaderCharacterId.has_value())
            result["forcedLeaderCharacterId"] = forcedLeaderCharacterId.value();
        if (target_bonus_list.has_value())
            result["target_bonus_list"] = target_bonus_list.value();
        if (custom_bonus_character_ids.has_value())
            result["custom_bonus_character_ids"] = custom_bonus_character_ids.value();
        if (custom_bonus_attr.has_value())
            result["custom_bonus_attr"] = custom_bonus_attr.value();
        if (custom_bonus_character_support_units.has_value())
            result["custom_bonus_character_support_units"] = custom_bonus_character_support_units.value();
        if (skill_reference_choose_strategy.has_value())
            result["skill_reference_choose_strategy"] = skill_reference_choose_strategy.value();
        if (keep_after_training_state.has_value())
            result["keep_after_training_state"] = keep_after_training_state.value();
        if (multi_unit_bonus_evaluation.has_value())
            result["multi_unit_bonus_evaluation"] = multi_unit_bonus_evaluation.value();
        if (multi_live_teammate_score_up.has_value())
            result["multi_live_teammate_score_up"] = multi_live_teammate_score_up.value();
        if (multi_live_teammate_power.has_value())
            result["multi_live_teammate_power"] = multi_live_teammate_power.value();
        if (best_skill_as_leader.has_value())
            result["best_skill_as_leader"] = best_skill_as_leader.value();
        if (multi_live_score_up_lower_bound.has_value())
            result["multi_live_score_up_lower_bound"] = multi_live_score_up_lower_bound.value();
        if (skill_order_choose_strategy.has_value())
            result["skill_order_choose_strategy"] = skill_order_choose_strategy.value();
        if (specific_skill_order.has_value())
            result["specific_skill_order"] = specific_skill_order.value();
        if (music_chart.has_value())
            result["music_chart"] = music_chart.value();
        if (micro_options.has_value())
            result["micro_options"] = micro_options->to_dict();
        if (sa_options.has_value())
            result["sa_options"] = sa_options->to_dict();
        if (ga_options.has_value())
            result["ga_options"] = ga_options->to_dict();
        return result;
    }

    static PyDeckRecommendOptions from_dict(const py::dict& dict) {
        PyDeckRecommendOptions options;
        if (dict.contains("target"))                options.target = dict["target"].cast<std::string>();
        if (dict.contains("algorithm"))             options.algorithm = dict["algorithm"].cast<std::string>();
        if (dict.contains("region"))                options.region = dict["region"].cast<std::string>();
        if (dict.contains("user_data_file_path"))   options.user_data_file_path = dict["user_data_file_path"].cast<std::string>();
        if (dict.contains("user_data_str"))         options.user_data_str = dict["user_data_str"].cast<py::bytes>();
        if (dict.contains("live_type"))             options.live_type = dict["live_type"].cast<std::string>();
        if (dict.contains("music_id"))              options.music_id = dict["music_id"].cast<int>();
        if (dict.contains("music_diff"))            options.music_diff = dict["music_diff"].cast<std::string>();
        if (dict.contains("event_id"))              options.event_id = dict["event_id"].cast<int>();
        if (dict.contains("event_me_unit"))        options.event_me_unit = dict["event_me_unit"].cast<std::string>();
        if (dict.contains("event_attr"))            options.event_attr = dict["event_attr"].cast<std::string>();
        if (dict.contains("event_unit"))            options.event_unit = dict["event_unit"].cast<std::string>();
        if (dict.contains("event_type"))            options.event_type = dict["event_type"].cast<std::string>();
        if (dict.contains("world_bloom_character_id"))
            options.world_bloom_character_id = dict["world_bloom_character_id"].cast<int>();
        if (dict.contains("world_bloom_event_turn"))
            options.world_bloom_event_turn = dict["world_bloom_event_turn"].cast<int>();
        if (dict.contains("world_bloom_finale_turn"))
            options.world_bloom_finale_turn = dict["world_bloom_finale_turn"].cast<int>();
        if (dict.contains("challenge_live_character_id"))
            options.challenge_live_character_id = dict["challenge_live_character_id"].cast<int>();
        if (dict.contains("limit"))                 options.limit = dict["limit"].cast<int>();
        if (dict.contains("member"))                options.member = dict["member"].cast<int>();
        if (dict.contains("timeout_ms"))            options.timeout_ms = dict["timeout_ms"].cast<int>();

        if (dict.contains("rarity_1_config"))
            options.rarity_1_config = PyCardConfig::from_dict(dict["rarity_1_config"].cast<py::dict>());
        if (dict.contains("rarity_2_config"))
            options.rarity_2_config = PyCardConfig::from_dict(dict["rarity_2_config"].cast<py::dict>());
        if (dict.contains("rarity_3_config"))
            options.rarity_3_config = PyCardConfig::from_dict(dict["rarity_3_config"].cast<py::dict>());
        if (dict.contains("rarity_birthday_config"))
            options.rarity_birthday_config = PyCardConfig::from_dict(dict["rarity_birthday_config"].cast<py::dict>());
        if (dict.contains("rarity_4_config"))
            options.rarity_4_config = PyCardConfig::from_dict(dict["rarity_4_config"].cast<py::dict>());    
        if (dict.contains("single_card_configs")) {
            options.single_card_configs = std::vector<PySingleCardConfig>();
            for (const auto& item : dict["single_card_configs"].cast<py::list>()) {
                options.single_card_configs->push_back(PySingleCardConfig::from_dict(item.cast<py::dict>()));
            }
        }
        if (dict.contains("support_master_max"))
            options.support_master_max = dict["support_master_max"].cast<bool>();
        if (dict.contains("support_skill_max"))
            options.support_skill_max = dict["support_skill_max"].cast<bool>();
        
        if (dict.contains("filter_other_unit"))
            options.filter_other_unit = dict["filter_other_unit"].cast<bool>();
        if (dict.contains("fixed_cards"))
            options.fixed_cards = dict["fixed_cards"].cast<std::vector<int>>();
        if (dict.contains("fixed_characters"))
            options.fixed_characters = dict["fixed_characters"].cast<std::vector<int>>();
        if (dict.contains("forcedLeaderCharacterId"))
            options.forcedLeaderCharacterId = dict["forcedLeaderCharacterId"].cast<int>();
        if (dict.contains("target_bonus_list"))
            options.target_bonus_list = dict["target_bonus_list"].cast<std::vector<int>>();
        if (dict.contains("custom_bonus_character_ids"))
            options.custom_bonus_character_ids = dict["custom_bonus_character_ids"].cast<std::vector<int>>();
        if (dict.contains("custom_bonus_attr"))
            options.custom_bonus_attr = dict["custom_bonus_attr"].cast<std::string>();
        if (dict.contains("custom_bonus_character_support_units"))
            options.custom_bonus_character_support_units = dict["custom_bonus_character_support_units"].cast<std::unordered_map<int, std::string>>();
        if (dict.contains("skill_reference_choose_strategy"))
            options.skill_reference_choose_strategy = dict["skill_reference_choose_strategy"].cast<std::string>();
        if (dict.contains("keep_after_training_state"))
            options.keep_after_training_state = dict["keep_after_training_state"].cast<bool>();
        if (dict.contains("multi_unit_bonus_evaluation"))
            options.multi_unit_bonus_evaluation = dict["multi_unit_bonus_evaluation"].cast<std::string>();
        if (dict.contains("multi_live_teammate_score_up"))
            options.multi_live_teammate_score_up = dict["multi_live_teammate_score_up"].cast<int>();
        if (dict.contains("multi_live_teammate_power"))
            options.multi_live_teammate_power = dict["multi_live_teammate_power"].cast<int>();
        if (dict.contains("best_skill_as_leader"))
            options.best_skill_as_leader = dict["best_skill_as_leader"].cast<bool>();
        if (dict.contains("multi_live_score_up_lower_bound"))
            options.multi_live_score_up_lower_bound = dict["multi_live_score_up_lower_bound"].cast<double>();
        if (dict.contains("skill_order_choose_strategy"))
            options.skill_order_choose_strategy = dict["skill_order_choose_strategy"].cast<std::string>();
        if (dict.contains("specific_skill_order"))
            options.specific_skill_order = dict["specific_skill_order"].cast<std::vector<int>>();
        if (dict.contains("music_chart"))
            options.music_chart = dict["music_chart"].cast<std::optional<std::string>>();
        if (dict.contains("micro_options"))
            options.micro_options = PyMicroOptions::from_dict(dict["micro_options"].cast<py::dict>());
        if (dict.contains("sa_options"))
            options.sa_options = PySaOptions::from_dict(dict["sa_options"].cast<py::dict>());
        if (dict.contains("ga_options"))
            options.ga_options = PyGaOptions::from_dict(dict["ga_options"].cast<py::dict>());
        return options;
    }
};

// 单个Card推荐结果
struct PyRecommendCard {
    int card_id;
    int total_power;
    int base_power;
    double event_bonus_rate;
    int master_rank;
    int level;
    int skill_level;
    int skill_score_up;
    int skill_life_recovery;
    bool episode1_read;
    bool episode2_read;
    bool after_training;
    std::string default_image;
    bool has_canvas_bonus;

    py::dict to_dict() const {
        py::dict result;
        result["card_id"] = card_id;
        result["total_power"] = total_power;
        result["base_power"] = base_power;
        result["event_bonus_rate"] = event_bonus_rate;
        result["master_rank"] = master_rank;
        result["level"] = level;
        result["skill_level"] = skill_level;
        result["skill_score_up"] = skill_score_up;
        result["skill_life_recovery"] = skill_life_recovery;
        result["episode1_read"] = episode1_read;
        result["episode2_read"] = episode2_read;
        result["after_training"] = after_training;
        result["default_image"] = default_image;
        result["has_canvas_bonus"] = has_canvas_bonus;
        return result;
    }
    static PyRecommendCard from_dict(const py::dict& dict) {
        PyRecommendCard card;
        card.card_id = dict["card_id"].cast<int>();
        card.total_power = dict["total_power"].cast<int>();
        card.base_power = dict["base_power"].cast<int>();
        card.event_bonus_rate = dict["event_bonus_rate"].cast<double>();
        card.master_rank = dict["master_rank"].cast<int>();
        card.level = dict["level"].cast<int>();
        card.skill_level = dict["skill_level"].cast<int>();
        card.skill_score_up = dict["skill_score_up"].cast<int>();
        card.skill_life_recovery = dict["skill_life_recovery"].cast<int>();
        card.episode1_read = dict["episode1_read"].cast<bool>();
        card.episode2_read = dict["episode2_read"].cast<bool>();
        card.after_training = dict["after_training"].cast<bool>();
        card.default_image = dict["default_image"].cast<std::string>();
        card.has_canvas_bonus = dict["has_canvas_bonus"].cast<bool>();
        return card;
    }
};

struct PyRecommendSupportDeckCard {
    int card_id;
    double bonus;
    int skill_level;
    int master_rank;
    int level;
    bool after_training;
    std::string default_image;

    py::dict to_dict() const {
        py::dict result;
        result["card_id"] = card_id;
        result["bonus"] = bonus;
        result["skill_level"] = skill_level;
        result["master_rank"] = master_rank;
        result["level"] = level;
        result["after_training"] = after_training;
        result["default_image"] = default_image;
        return result;
    }

    static PyRecommendSupportDeckCard from_dict(const py::dict& dict) {
        PyRecommendSupportDeckCard card;
        card.card_id = dict["card_id"].cast<int>();
        card.bonus = dict["bonus"].cast<double>();
        card.skill_level = dict.contains("skill_level") ? dict["skill_level"].cast<int>() : 1;
        card.master_rank = dict.contains("master_rank") ? dict["master_rank"].cast<int>() : 0;
        card.level = dict.contains("level") ? dict["level"].cast<int>() : 1;
        card.after_training = dict.contains("after_training") ? dict["after_training"].cast<bool>() : false;
        card.default_image = dict.contains("default_image") ? dict["default_image"].cast<std::string>() : "";
        return card;
    }
};

// 谱面精算结果
struct PyChartScore {
    int score = 0;
    int score_min = 0;
    int score_max = 0;
    std::optional<int> micro_score;
    std::optional<int> micro_score_max;

    py::dict to_dict() const {
        py::dict result;
        result["score"] = score;
        result["score_min"] = score_min;
        result["score_max"] = score_max;
        result["micro_score"] = micro_score;
        result["micro_score_max"] = micro_score_max;
        return result;
    }
    static PyChartScore from_dict(const py::dict& dict) {
        PyChartScore result;
        result.score = dict["score"].cast<int>();
        result.score_min = dict["score_min"].cast<int>();
        result.score_max = dict["score_max"].cast<int>();
        result.micro_score = dict["micro_score"].cast<std::optional<int>>();
        result.micro_score_max = dict["micro_score_max"].cast<std::optional<int>>();
        return result;
    }
};

// 谱面上的一个微操点
struct PyMicroPoint {
    double time = 0;
    std::string note_type;
    bool critical = false;
    int skill_index = 0;
    double aim_ms = 0;
    double earliest_ms = 0;
    double latest_ms = 0;
    double success_rate = 0;
    double skill_score = 0;

    py::dict to_dict() const {
        py::dict result;
        result["time"] = time;
        result["note_type"] = note_type;
        result["critical"] = critical;
        result["skill_index"] = skill_index;
        result["aim_ms"] = aim_ms;
        result["earliest_ms"] = earliest_ms;
        result["latest_ms"] = latest_ms;
        result["success_rate"] = success_rate;
        result["skill_score"] = skill_score;
        return result;
    }
    static PyMicroPoint from_dict(const py::dict& dict) {
        PyMicroPoint point;
        point.time = dict["time"].cast<double>();
        point.note_type = dict["note_type"].cast<std::string>();
        point.critical = dict["critical"].cast<bool>();
        point.skill_index = dict["skill_index"].cast<int>();
        point.aim_ms = dict["aim_ms"].cast<double>();
        point.earliest_ms = dict["earliest_ms"].cast<double>();
        point.latest_ms = dict["latest_ms"].cast<double>();
        point.success_rate = dict["success_rate"].cast<double>();
        point.skill_score = dict["skill_score"].cast<double>();
        return point;
    }
};

// 单个Deck推荐结果
struct PyRecommendDeck {
    int score;
    int live_score;
    int mysekai_event_point;
    int total_power;
    int base_power;
    int area_item_bonus_power;
    int character_bonus_power;
    int honor_bonus_power;
    int fixture_bonus_power;
    int gate_bonus_power;
    double event_bonus_rate;
    double support_deck_bonus_rate;
    double multi_live_score_up;
    std::optional<PyChartScore> chart_score;
    std::vector<PyRecommendSupportDeckCard> support_deck_cards;
    std::vector<PyRecommendCard> cards;

    py::dict to_dict() const {
        py::dict result;
        result["score"] = score;
        result["live_score"] = live_score;
        result["mysekai_event_point"] = mysekai_event_point;
        result["total_power"] = total_power;
        result["base_power"] = base_power;
        result["area_item_bonus_power"] = area_item_bonus_power;
        result["character_bonus_power"] = character_bonus_power;
        result["honor_bonus_power"] = honor_bonus_power;
        result["fixture_bonus_power"] = fixture_bonus_power;
        result["gate_bonus_power"] = gate_bonus_power;
        result["event_bonus_rate"] = event_bonus_rate;
        result["support_deck_bonus_rate"] = support_deck_bonus_rate;
        result["multi_live_score_up"] = multi_live_score_up;
        if (chart_score.has_value())
            result["chart_score"] = chart_score->to_dict();
        else
            result["chart_score"] = py::none();

        py::list support_deck_card_list;
        for (const auto& card : support_deck_cards) {
            support_deck_card_list.append(card.to_dict());
        }
        result["support_deck_cards"] = support_deck_card_list;

        py::list card_list;
        for (const auto& card : cards) {
            card_list.append(card.to_dict());
        }
        result["cards"] = card_list;

        return result;
    }
    static PyRecommendDeck from_dict(const py::dict& dict) {
        PyRecommendDeck deck;
        deck.score = dict["score"].cast<int>();
        deck.live_score = dict["live_score"].cast<int>();
        deck.mysekai_event_point = dict["mysekai_event_point"].cast<int>();
        deck.total_power = dict["total_power"].cast<int>();
        deck.base_power = dict["base_power"].cast<int>();
        deck.area_item_bonus_power = dict["area_item_bonus_power"].cast<int>();
        deck.character_bonus_power = dict["character_bonus_power"].cast<int>();
        deck.honor_bonus_power = dict["honor_bonus_power"].cast<int>();
        deck.fixture_bonus_power = dict["fixture_bonus_power"].cast<int>();
        deck.gate_bonus_power = dict["gate_bonus_power"].cast<int>();
        deck.event_bonus_rate = dict["event_bonus_rate"].cast<double>();
        deck.support_deck_bonus_rate = dict["support_deck_bonus_rate"].cast<double>();
        deck.multi_live_score_up = dict["multi_live_score_up"].cast<double>();
        if (dict.contains("chart_score") && !dict["chart_score"].is_none())
            deck.chart_score = PyChartScore::from_dict(dict["chart_score"].cast<py::dict>());

        if (dict.contains("support_deck_cards")) {
            auto support_deck_card_list = dict["support_deck_cards"].cast<py::list>();
            for (const auto& item : support_deck_card_list) {
                deck.support_deck_cards.push_back(PyRecommendSupportDeckCard::from_dict(item.cast<py::dict>()));
            }
        }

        auto card_list = dict["cards"].cast<py::list>();
        for (const auto& item : card_list) {
            deck.cards.push_back(PyRecommendCard::from_dict(item.cast<py::dict>()));
        }
        
        return deck;
    }
};

// 返回python的推荐结果
struct PyDeckRecommendResult {
    std::vector<PyRecommendDeck> decks;
    // 算法搜索耗时（毫秒），不含options/userdata解析与结果转换
    double cost_ms = 0.0;
    // 分数系数的来源："chart"（谱面）或"music_metas"
    std::string score_source = "music_metas";
    // 传入的谱面无法使用的原因
    std::optional<std::string> chart_error;
    std::optional<std::string> chart_error_code;
    std::vector<PyMicroPoint> micro_points;

    py::dict to_dict() const {
        py::dict result;
        py::list deck_list;
        for (const auto& deck : decks) {
            deck_list.append(deck.to_dict());
        }
        result["decks"] = deck_list;
        result["cost_ms"] = cost_ms;
        result["score_source"] = score_source;
        result["chart_error"] = chart_error;
        result["chart_error_code"] = chart_error_code;
        py::list micro_point_list;
        for (const auto& point : micro_points)
            micro_point_list.append(point.to_dict());
        result["micro_points"] = micro_point_list;
        return result;
    }
    static PyDeckRecommendResult from_dict(const py::dict& dict) {
        PyDeckRecommendResult result;
        auto deck_list = dict["decks"].cast<py::list>();
        for (const auto& item : deck_list) {
            result.decks.push_back(PyRecommendDeck::from_dict(item.cast<py::dict>()));
        }
        if (dict.contains("cost_ms")) {
            result.cost_ms = dict["cost_ms"].cast<double>();
        }
        if (dict.contains("score_source"))
            result.score_source = dict["score_source"].cast<std::string>();
        if (dict.contains("chart_error"))
            result.chart_error = dict["chart_error"].cast<std::optional<std::string>>();
        if (dict.contains("chart_error_code"))
            result.chart_error_code = dict["chart_error_code"].cast<std::optional<std::string>>();
        if (dict.contains("micro_points")) {
            for (const auto& item : dict["micro_points"].cast<py::list>())
                result.micro_points.push_back(PyMicroPoint::from_dict(item.cast<py::dict>()));
        }
        return result;
    }
};

static py::dict recommend_area_item_to_py(const RecommendAreaItem& item) {
    py::dict result;
    result["area_id"] = item.areaId;
    result["area_type"] = mappedEnumToString(EnumMap::areaType, item.areaType);
    result["area_view_type"] = mappedEnumToString(EnumMap::viewType, item.areaViewType);
    result["area_item_id"] = item.areaItemId;
    result["next_level"] = item.nextLevel;
    result["shop_item_id"] = item.shopItemId;
    py::dict cost;
    cost["coin"] = item.cost.coin;
    cost["seed"] = item.cost.seed;
    cost["szk"] = item.cost.szk;
    result["cost"] = cost;
    result["power"] = item.power;
    result["power_per_coin"] = item.powerPerCoin;
    return result;
}

static py::dict recommend_music_to_py(const RecommendMusic& music) {
    py::dict result;
    result["music_id"] = music.musicId;
    result["difficulty"] = mappedEnumToString(EnumMap::musicDifficulty, music.difficulty);
    result["live_score"] = music.liveScore;
    if (music.eventPoint.has_value()) {
        result["event_point"] = music.eventPoint.value();
    } else {
        result["event_point"] = py::none();
    }
    return result;
}

static py::dict live_exact_detail_to_py(const LiveExactDetail& detail) {
    py::dict result;
    result["total"] = detail.total;
    result["active_bonus"] = detail.activeBonus;
    py::list notes;
    for (const auto& note : detail.notes) {
        py::dict noteResult;
        noteResult["note_coefficient"] = note.noteCoefficient;
        noteResult["combo_coefficient"] = note.comboCoefficient;
        noteResult["judge_coefficient"] = note.judgeCoefficient;
        noteResult["effect_bonuses"] = note.effectBonuses;
        noteResult["score"] = note.score;
        notes.append(noteResult);
    }
    result["notes"] = notes;
    return result;
}

// recommend_music输入卡组的数值校验（卡牌数量由live计算本身校验）
static void validate_music_deck_from_py(const PyRecommendDeck& pyDeck) {
    check_int_range(pyDeck.total_power, 0, MAX_DECK_POWER, "deck total_power");
    check_double_range(pyDeck.event_bonus_rate, 0, MAX_BONUS_RATE, "deck event_bonus_rate");
    check_double_range(pyDeck.support_deck_bonus_rate, 0, MAX_BONUS_RATE, "deck support_deck_bonus_rate");
    check_finite(pyDeck.multi_live_score_up, "deck multi_live_score_up");
    for (const auto& card : pyDeck.cards) {
        check_int_range(card.skill_score_up, 0, MAX_SKILL_SCORE_UP, "card skill_score_up");
        check_int_range(card.skill_life_recovery, 0, MAX_SKILL_LIFE_RECOVERY, "card skill_life_recovery");
        check_finite(card.event_bonus_rate, "card event_bonus_rate");
    }
}

static DeckDetail deck_detail_from_py(const PyRecommendDeck& pyDeck) {
    validate_music_deck_from_py(pyDeck);
    DeckDetail deck{};
    deck.power = DeckPowerDetail{
        .base = pyDeck.base_power,
        .areaItemBonus = pyDeck.area_item_bonus_power,
        .characterBonus = pyDeck.character_bonus_power,
        .honorBonus = pyDeck.honor_bonus_power,
        .fixtureBonus = pyDeck.fixture_bonus_power,
        .gateBonus = pyDeck.gate_bonus_power,
        .total = pyDeck.total_power,
    };
    deck.eventBonus = pyDeck.event_bonus_rate;
    deck.supportDeckBonus = pyDeck.support_deck_bonus_rate;
    deck.multiLiveScoreUp = pyDeck.multi_live_score_up;
    for (const auto& pyCard : pyDeck.cards) {
        deck.cards.push_back(DeckCardDetail{
            .cardId = pyCard.card_id,
            .level = pyCard.level,
            .skillLevel = pyCard.skill_level,
            .masterRank = pyCard.master_rank,
            .power = DeckCardPowerDetail{
                .base = pyCard.base_power,
                .areaItemBonus = 0,
                .characterBonus = 0,
                .fixtureBonus = 0,
                .gateBonus = 0,
                .total = pyCard.total_power,
            },
            .eventBonus = pyCard.event_bonus_rate,
            .skill = DeckCardSkillDetail{
                .scoreUp = double(pyCard.skill_score_up),
                .lifeRecovery = double(pyCard.skill_life_recovery),
            },
            .episode1Read = pyCard.episode1_read,
            .episode2Read = pyCard.episode2_read,
            .afterTraining = pyCard.after_training,
            // 只查不插：任意字符串不能撑大全局枚举表；未知值不参与live计算，按0处理
            .defaultImage = pyCard.default_image.empty()
                ? 0
                : findEnum(EnumMap::defaultImage, pyCard.default_image).value_or(0),
            .hasCanvasBonus = pyCard.has_canvas_bonus,
        });
    }
    return deck;
}

// 推荐主类
class SekaiDeckRecommend {

    mutable std::map<Region, std::shared_ptr<MasterData>> region_masterdata;
    mutable std::map<Region, std::shared_ptr<MusicMetas>> region_musicmetas;
    // recommend系列在无GIL下并发执行，与update_*互斥（读写锁）。
    mutable std::shared_mutex engine_mutex;

    struct DeckRecommendOptions {
        int liveType = 0;
        int eventId = 0;
        int worldBloomCharacterId = 0;
        int challengeLiveCharacterId = 0;
        DeckRecommendConfig config = {};
        DataProvider dataProvider = {};
        std::optional<ChartError> chartError = std::nullopt;
    };

    struct RegionDataSnapshot {
        std::shared_ptr<MasterData> masterData;
        std::shared_ptr<MusicMetas> musicMetas;
    };

    RegionDataSnapshot snapshot_region_data(
        Region region,
        const std::string& regionName,
        bool requireMusicMetas
    ) const {
        std::shared_lock<std::shared_mutex> lock(engine_mutex);
        auto masterDataIt = region_masterdata.find(region);
        if (masterDataIt == region_masterdata.end())
            throw std::invalid_argument("Master data not found for region: " + regionName);
        auto musicMetasIt = region_musicmetas.find(region);
        if (requireMusicMetas && musicMetasIt == region_musicmetas.end())
            throw std::invalid_argument("Music metas not found for region: " + regionName);
        return RegionDataSnapshot{
            masterDataIt->second,
            musicMetasIt == region_musicmetas.end() ? std::shared_ptr<MusicMetas>{} : musicMetasIt->second,
        };
    }

    Region get_region_from_py(const std::optional<std::string>& regionOption) const {
        if (!regionOption.has_value())
            throw std::invalid_argument("region is required.");
        if (!REGION_ENUM_MAP.count(regionOption.value()))
            throw std::invalid_argument("Invalid region: " + regionOption.value());
        return REGION_ENUM_MAP.at(regionOption.value());
    }

    std::shared_ptr<UserData> load_user_data_from_py(
        const PyDeckRecommendOptions& pyoptions,
        bool required
    ) const {
        auto userdata = std::make_shared<UserData>();
        if (pyoptions.user_data.has_value()) {
            userdata = pyoptions.user_data.value().user_data;
            // 默认构造的DeckRecommendUserData尚未加载，空指针会在引擎内解引用崩溃
            if (!userdata)
                throw std::invalid_argument("user_data has not been loaded: call load_from_file() or load_from_bytes() first.");
        }
        else if (pyoptions.user_data_file_path.has_value()) {
            check_file_size(pyoptions.user_data_file_path.value(), MAX_USER_DATA_BYTES, "user data file");
            userdata->loadFromFile(pyoptions.user_data_file_path.value());
        }
        else if (pyoptions.user_data_str.has_value()) {
            check_input_size(pyoptions.user_data_str.value().size(), MAX_USER_DATA_BYTES, "user_data_str");
            userdata->loadFromString(pyoptions.user_data_str.value());
        }
        else if (required)
            throw std::invalid_argument("Either user_data / user_data_file_path / user_data_str is required.");
        return userdata;
    }

    DataProvider construct_data_provider_from_py(
        const PyDeckRecommendOptions& pyoptions,
        bool requireUserData,
        bool requireMusicMetas
    ) const {
        Region region = get_region_from_py(pyoptions.region);
        auto regionData = snapshot_region_data(region, pyoptions.region.value(), requireMusicMetas);
        return DataProvider{
            region,
            regionData.masterData,
            load_user_data_from_py(pyoptions, requireUserData),
            regionData.musicMetas,
        };
    }

    int get_live_type_from_py(const PyDeckRecommendOptions& pyoptions) const {
        if (!pyoptions.live_type.has_value())
            throw std::invalid_argument("live_type is required.");
        if (!VALID_LIVE_TYPES.count(pyoptions.live_type.value()))
            throw std::invalid_argument("Invalid live type: " + pyoptions.live_type.value());
        if (pyoptions.live_type.value() == "mysekai")
            return Enums::LiveType::multi_live;
        return mapEnum(EnumMap::liveType, pyoptions.live_type.value());
    }

    int get_event_type_from_py(
        const PyDeckRecommendOptions& pyoptions,
        const DataProvider& dataProvider
    ) const {
        if (pyoptions.event_id.has_value()) {
            EventService eventService(dataProvider);
            return eventService.getEventType(pyoptions.event_id.value());
        }
        std::string eventType = pyoptions.event_type.value_or("marathon");
        if (!VALID_EVENT_TYPES.count(eventType))
            throw std::invalid_argument("Invalid event type: " + eventType);
        return mapEnum(EnumMap::eventType, eventType);
    }

    LiveSkillOrder get_live_skill_order_from_py(const PyDeckRecommendOptions& pyoptions) const {
        std::string skill_order_choose_strategy = pyoptions.skill_order_choose_strategy.value_or(DEFAULT_SKILL_ORDER_CHOOSE_STRATEGY);
        if (!VALID_SKILL_ORDER_CHOOSE_STRATEGIES.count(skill_order_choose_strategy))
            throw std::invalid_argument("Invalid skill order choose strategy: " + skill_order_choose_strategy);
        if (skill_order_choose_strategy == "average")
            return LiveSkillOrder::average;
        if (skill_order_choose_strategy == "max")
            return LiveSkillOrder::best;
        if (skill_order_choose_strategy == "min")
            return LiveSkillOrder::worst;
        return LiveSkillOrder::specific;
    }
    
    DeckRecommendOptions construct_options_from_py(const PyDeckRecommendOptions& pyoptions) const {
        DeckRecommendOptions options = {};

        // region
        if (!pyoptions.region.has_value())
            throw std::invalid_argument("region is required.");
        if (!REGION_ENUM_MAP.count(pyoptions.region.value()))
            throw std::invalid_argument("Invalid region: " + pyoptions.region.value());
        Region region = REGION_ENUM_MAP.at(pyoptions.region.value());

        // user data
        auto userdata = load_user_data_from_py(pyoptions, true);

        // region master data and music metas
        auto regionData = snapshot_region_data(region, pyoptions.region.value(), true);

        // dataProvider
        options.dataProvider = DataProvider{
            region,
            regionData.masterData,
            userdata,
            regionData.musicMetas
        };

        // liveType
        bool is_mysekai = false;
        if (!pyoptions.live_type.has_value())
            throw std::invalid_argument("live_type is required.");
        if (!VALID_LIVE_TYPES.count(pyoptions.live_type.value()))
            throw std::invalid_argument("Invalid live type: " + pyoptions.live_type.value());
        if (pyoptions.live_type.value() == "mysekai") {
            is_mysekai = true;
            options.liveType = mapEnum(EnumMap::liveType, "multi");
        }
        else
            options.liveType = mapEnum(EnumMap::liveType, pyoptions.live_type.value());
        bool is_challenge_live = Enums::LiveType::isChallenge(options.liveType);
        
        // eventId
        if (pyoptions.event_me_unit.has_value() && (
            is_challenge_live || pyoptions.event_id.has_value()
            || pyoptions.event_attr.has_value() || pyoptions.event_unit.has_value()
            || pyoptions.world_bloom_event_turn.has_value() || pyoptions.world_bloom_finale_turn.has_value()
            || pyoptions.world_bloom_character_id.has_value()
            || pyoptions.custom_bonus_attr.has_value() || pyoptions.custom_bonus_character_ids.has_value()
            || pyoptions.event_type.value_or("marathon") != "marathon")) {
            throw std::invalid_argument("event_me_unit requires a marathon simulation without other event or custom bonus selectors.");
        }
        if (pyoptions.event_me_unit.has_value()) {
            if (!VALID_UNIT_TYPES.count(*pyoptions.event_me_unit))
                throw std::invalid_argument("Invalid memory event unit: " + *pyoptions.event_me_unit);
            options.eventId = options.dataProvider.masterData->getMemoryEventFakeEventId(
                mapEnum(EnumMap::unit, *pyoptions.event_me_unit));
        }
        else if (pyoptions.event_id.has_value()) {
            if (is_challenge_live)
                throw std::invalid_argument("event_id is not valid for challenge live.");
            options.eventId = pyoptions.event_id.value();
            findOrThrow(options.dataProvider.masterData->events, [&](const Event& it) {
                return it.id == options.eventId;
            }, "Event not found for eventId: " + std::to_string(options.eventId));
        }
        else {
            if (!is_challenge_live) {
                // 活动类型，没有指定则默认马拉松
                auto event_type = pyoptions.event_type.value_or("marathon");
                if (!VALID_EVENT_TYPES.count(event_type))
                    throw std::invalid_argument("Invalid event type: " + event_type);    
                auto event_type_enum = mapEnum(EnumMap::eventType, event_type);
                
                if (pyoptions.world_bloom_finale_turn.has_value()) {
                    int turn = pyoptions.world_bloom_finale_turn.value();
                    if (turn < 2 || turn > 3)
                        throw std::invalid_argument("Invalid world bloom finale turn: " + std::to_string(turn));
                    options.eventId = turn == 2
                        ? legacyWorldBloom2FinaleEventId
                        : options.dataProvider.masterData->getWorldBloomFakeFinaleEventId(turn);
                } else if (pyoptions.world_bloom_event_turn.has_value()) {
                    // liveType非挑战，没有传入eventId时，首先尝试模拟WL组卡
                    int turn = pyoptions.world_bloom_event_turn.value();
                    if (turn < 1 || turn > 3)
                        throw std::invalid_argument("Invalid world bloom event turn: " + std::to_string(turn));
                    if (turn == 3) {
                        if (!pyoptions.world_bloom_character_id.has_value())
                            throw std::invalid_argument("world_bloom_character_id is required for world bloom 3 fake event.");
                        int part = options.dataProvider.masterData->getWorldBloom3PartByCharacterId(pyoptions.world_bloom_character_id.value());
                        options.eventId = options.dataProvider.masterData->getWorldBloomFakeEventId(turn, part);
                    } else {
                        if (!pyoptions.event_unit.has_value())
                            throw std::invalid_argument("event_unit is required for world bloom fake event.");
                        if (!VALID_UNIT_TYPES.count(pyoptions.event_unit.value()))
                            throw std::invalid_argument("Invalid event unit: " + pyoptions.event_unit.value());
                        auto unit = mapEnum(EnumMap::unit, pyoptions.event_unit.value());
                        options.eventId = options.dataProvider.masterData->getWorldBloomFakeEventId(turn, unit);
                    }

                } else if (pyoptions.event_attr.has_value() || pyoptions.event_unit.has_value()) {
                    // 然后尝试指定团+颜色组卡
                    if (!pyoptions.event_attr.has_value() || !pyoptions.event_unit.has_value())
                        throw std::invalid_argument("event_attr and event_unit must be specified together.");
                    if (!VALID_EVENT_ATTRS.count(pyoptions.event_attr.value()))
                        throw std::invalid_argument("Invalid event attr: " + pyoptions.event_attr.value());
                    if (!VALID_UNIT_TYPES.count(pyoptions.event_unit.value()))
                        throw std::invalid_argument("Invalid event unit: " + pyoptions.event_unit.value());
                    auto unit = mapEnum(EnumMap::unit, pyoptions.event_unit.value());
                    auto attr = mapEnum(EnumMap::attr, pyoptions.event_attr.value());
                    options.eventId = options.dataProvider.masterData->getUnitAttrFakeEventId(event_type_enum, unit, attr);

                } else {
                    // 最后无活动组卡
                    options.eventId = options.dataProvider.masterData->getNoEventFakeEventId(event_type_enum);
                }
            } else {
                options.eventId = 0;    
            }
        }

        // challengeLiveCharacterId
        if (pyoptions.challenge_live_character_id.has_value()) {
            options.challengeLiveCharacterId = pyoptions.challenge_live_character_id.value();
            if (options.challengeLiveCharacterId < 1 || options.challengeLiveCharacterId > 26)
                throw std::invalid_argument("Invalid challenge character ID: " + std::to_string(options.challengeLiveCharacterId));
        }
        else {
            if (is_challenge_live)
                throw std::invalid_argument("challenge_live_character_id is required for challenge live.");
        }

        // worldBloomCharacterId
        if (pyoptions.world_bloom_character_id.has_value()) {
            options.worldBloomCharacterId = pyoptions.world_bloom_character_id.value();
            if (options.worldBloomCharacterId < 1 || options.worldBloomCharacterId > 26)
                throw std::invalid_argument("Invalid world bloom character ID: " + std::to_string(options.worldBloomCharacterId));
            if (!pyoptions.world_bloom_finale_turn.has_value()) {
                findOrThrow(options.dataProvider.masterData->worldBlooms, [&](const WorldBloom& it) {
                    return it.eventId == options.eventId && it.gameCharacterId == options.worldBloomCharacterId;
                }, "World bloom chapter not found for eventId: " + std::to_string(options.eventId) + ", characterId: " + std::to_string(options.worldBloomCharacterId));
            }
        }

        // config
        {
            auto config = DeckRecommendConfig();

            // target
            if (is_mysekai) {
                // 虽然传参的时候用live类型，但是暂时用target标记Mysekai组卡
                config.target = RecommendTarget::Mysekai;
            } else {
                std::string target = pyoptions.target.value_or(DEFAULT_TARGET);
                if (!VALID_TARGETS.count(target))
                    throw std::invalid_argument("Invalid target: " + target);
                if (target == "score")
                    config.target = RecommendTarget::Score;
                else if (target == "skill")
                    config.target = RecommendTarget::Skill;
                else if (target == "power")
                    config.target = RecommendTarget::Power;
                else if (target == "bonus")
                    config.target = RecommendTarget::Bonus;
            }

            // bonus list for target == bonus
            if (pyoptions.target_bonus_list.value_or(std::vector<int>{}).size()) {
                if (config.target != RecommendTarget::Bonus)
                    throw std::invalid_argument("target_bonus_list is only valid for bonus target.");
                for (int bonus : pyoptions.target_bonus_list.value())
                    check_int_range(bonus, 0, MAX_TARGET_BONUS, "target bonus");
                config.bonusList = pyoptions.target_bonus_list.value();
            } else {
                config.bonusList = {};
            }
            
            // 自定义混活组卡
            if (pyoptions.custom_bonus_attr.has_value()) {
                const auto& customBonusAttr = pyoptions.custom_bonus_attr.value();
                if (!VALID_EVENT_ATTRS.count(customBonusAttr)) {
                    throw std::invalid_argument("Invalid custom bonus attr: " + customBonusAttr);
                }
                config.customBonusAttr = mapEnum(EnumMap::attr, customBonusAttr);
            }

            if (pyoptions.custom_bonus_character_ids.has_value()) {
                std::set<int> uniqueCids{};
                std::vector<int> cids{};
                for (int cid : pyoptions.custom_bonus_character_ids.value()) {
                    if (cid < 1 || cid > 26) {
                        throw std::invalid_argument("Invalid custom bonus character ID: " + std::to_string(cid));
                    }
                    if (uniqueCids.count(cid)) {
                        throw std::invalid_argument("Duplicate custom bonus character ID: " + std::to_string(cid));
                    }
                    uniqueCids.insert(cid);
                    cids.push_back(cid);
                }
                config.customBonusCharacterIds = cids;
            }

            if (pyoptions.custom_bonus_character_support_units.has_value()) {
                std::unordered_map<int, int> supportUnits{};
                for (const auto& [cid, unitName] : pyoptions.custom_bonus_character_support_units.value()) {
                    if (cid < 1 || cid > 26) {
                        throw std::invalid_argument("Invalid custom bonus support unit character ID: " + std::to_string(cid));
                    }
                    if (cid < 21 || cid > 26) {
                        throw std::invalid_argument("custom bonus support unit is only valid for virtual singer characters.");
                    }
                    if (!VALID_UNIT_TYPES.count(unitName) || unitName == "piapro") {
                        throw std::invalid_argument("Invalid custom bonus support unit: " + unitName);
                    }
                    if (!config.customBonusCharacterIds.has_value() ||
                        std::find(config.customBonusCharacterIds.value().begin(), config.customBonusCharacterIds.value().end(), cid) == config.customBonusCharacterIds.value().end()) {
                        throw std::invalid_argument("custom bonus support unit character ID must be included in custom_bonus_character_ids: " + std::to_string(cid));
                    }
                    supportUnits[cid] = mapEnum(EnumMap::unit, unitName);
                }
                config.customBonusSupportUnits = supportUnits;
            }

            // algorithm
            // 挑战live卡池小（单角色），精确DFS比启发式算法更快且带最优保证，
            // 未显式指定算法时默认使用DFS；显式指定仍然生效
            std::string algorithm = pyoptions.algorithm.value_or(is_challenge_live ? "dfs" : DEFAULT_ALGORITHM);
            if (!VALID_ALGORITHMS.count(algorithm))
                throw std::invalid_argument("Invalid algorithm: " + algorithm);
            if (algorithm == "sa")
                config.algorithm = RecommendAlgorithm::SA;
            else if (algorithm == "dfs")
                config.algorithm = RecommendAlgorithm::DFS;
            else if (algorithm == "ga")
                config.algorithm = RecommendAlgorithm::GA;
            else if (algorithm == "dfs_ga")
                config.algorithm = RecommendAlgorithm::DFS_GA;
            else if (algorithm == "rl")
                config.algorithm = RecommendAlgorithm::RL;
            else if (algorithm == "xbb")
                config.algorithm = RecommendAlgorithm::XBB;

            // filter other unit
            if (pyoptions.filter_other_unit.has_value()) {
                config.filterOtherUnit = pyoptions.filter_other_unit.value();
            }
            else {
                config.filterOtherUnit = false;
            }

            // music
            if (!pyoptions.music_id.has_value())
                throw std::invalid_argument("music_id is required.");
            if (!pyoptions.music_diff.has_value())
                throw std::invalid_argument("music_diff is required.");
            config.musicId = pyoptions.music_id.value();
            if (!VALID_MUSIC_DIFFS.count(pyoptions.music_diff.value()))
                throw std::invalid_argument("Invalid music difficulty: " + pyoptions.music_diff.value());
            config.musicDiff = mapEnum(EnumMap::musicDifficulty, pyoptions.music_diff.value());
            findOrThrow(options.dataProvider.musicMetas->metas, [&](const MusicMeta& it) {
                return it.music_id == config.musicId && it.difficulty == config.musicDiff;
            }, "Music meta not found for musicId: " + std::to_string(config.musicId) + ", difficulty: " + pyoptions.music_diff.value());
            
            // limit
            if (pyoptions.limit.has_value()) {
                config.limit = pyoptions.limit.value();
                if (config.limit < 1 || config.limit > MAX_RECOMMEND_LIMIT)
                    throw std::invalid_argument("Invalid limit: " + std::to_string(config.limit));
            }
            else {
                config.limit = 10;
            }

            // member
            if (pyoptions.member.has_value()) {
                config.member = pyoptions.member.value();
                if (config.member < 2 || config.member > 5)
                    throw std::invalid_argument("Invalid member count: " + std::to_string(config.member));
            }
            else {
                config.member = 5;
            }

            // fixed cards
            if (pyoptions.fixed_cards.has_value()) {
                auto fixed_cards = pyoptions.fixed_cards.value();
                if (int(fixed_cards.size()) > config.member)
                    throw std::invalid_argument("Fixed cards size exceeds member count.");
                for (const auto& card_id : fixed_cards) {
                    findOrThrow(options.dataProvider.masterData->cards, [&](const Card& it) {
                        return it.id == card_id;
                    }, "Invalid fixed card ID: " + std::to_string(card_id));
                }
                config.fixedCards = fixed_cards;
            }

            // fixed characters
            if (pyoptions.fixed_characters.has_value()) {
                auto fixed_characters = pyoptions.fixed_characters.value();
                if (int(fixed_characters.size()) > config.member)
                    throw std::invalid_argument("Fixed characters size exceeds member count.");
                if (is_challenge_live)
                    throw std::invalid_argument("fixed_characters is not valid for challenge live.");
                for (const auto& character_id : fixed_characters) {
                    if (character_id < 1 || character_id > 26)
                        throw std::invalid_argument("Invalid fixed character ID: " + std::to_string(character_id));
                }
                config.fixedCharacters = fixed_characters;
            }

            // forced leader character
            if (pyoptions.forcedLeaderCharacterId.has_value()) {
                auto character_id = pyoptions.forcedLeaderCharacterId.value();
                if (character_id < 1 || character_id > 26)
                    throw std::invalid_argument("Invalid forced leader character ID: " + std::to_string(character_id));
                config.forcedLeaderCharacterId = character_id;
            }

            // skill reference choose strategy
            std::string skill_reference_choose_strategy = pyoptions.skill_reference_choose_strategy.value_or(DEFAULT_SKILL_REFERENCE_CHOOSE_STRATEGY);
            if (!VALID_SKILL_REFERENCE_CHOOSE_STRATEGIES.count(skill_reference_choose_strategy))
                throw std::invalid_argument("Invalid skill reference choose strategy: " + skill_reference_choose_strategy);
            if (skill_reference_choose_strategy == "average")
                config.skillReferenceChooseStrategy = SkillReferenceChooseStrategy::Average;
            else if (skill_reference_choose_strategy == "max")
                config.skillReferenceChooseStrategy = SkillReferenceChooseStrategy::Max;
            else if (skill_reference_choose_strategy == "min")
                config.skillReferenceChooseStrategy = SkillReferenceChooseStrategy::Min;

            // keep after training state
            if (pyoptions.keep_after_training_state.has_value()) {
                config.keepAfterTrainingState = pyoptions.keep_after_training_state.value();
            }

            // multi unit bonus evaluation
            config.multiUnitBonusEvaluation = parse_multi_unit_bonus_evaluation(pyoptions.multi_unit_bonus_evaluation);

            // multi live teammate score up
            if (pyoptions.multi_live_teammate_score_up.has_value()) {
                config.multiTeammateScoreUp = pyoptions.multi_live_teammate_score_up.value();
                if (!Enums::LiveType::isMulti(options.liveType))
                    throw std::invalid_argument("multi_live_teammate_score_up is only valid for multi live.");
                if (config.multiTeammateScoreUp < 0 || config.multiTeammateScoreUp > 1000)
                    throw std::invalid_argument("Invalid multi live teammate score up: " + std::to_string(config.multiTeammateScoreUp.value()));
            }

            // multi live teammate power
            if (pyoptions.multi_live_teammate_power.has_value()) {
                config.multiTeammatePower = pyoptions.multi_live_teammate_power.value();
                if (!Enums::LiveType::isMulti(options.liveType))
                    throw std::invalid_argument("multi_live_teammate_power is only valid for multi live.");
                if (config.multiTeammatePower < 0 || config.multiTeammatePower > 10000000)
                    throw std::invalid_argument("Invalid multi live teammate power: " + std::to_string(config.multiTeammatePower.value()));
            }

            // best skill as leader
            if (pyoptions.best_skill_as_leader.has_value()) {
                config.bestSkillAsLeader = pyoptions.best_skill_as_leader.value();
            }

            // multi live score up lower bound
            if (pyoptions.multi_live_score_up_lower_bound.has_value()) {
                if (!Enums::LiveType::isMulti(options.liveType))
                    throw std::invalid_argument("multi_live_score_up_lower_bound is only valid for multi live.");
                check_finite(pyoptions.multi_live_score_up_lower_bound.value(), "multi live score up lower bound");
                config.multiScoreUpLowerBound = pyoptions.multi_live_score_up_lower_bound.value();
            }

            // skill order choose strategy
            std::string skill_order_choose_strategy = pyoptions.skill_order_choose_strategy.value_or(DEFAULT_SKILL_ORDER_CHOOSE_STRATEGY);
            if (!VALID_SKILL_ORDER_CHOOSE_STRATEGIES.count(skill_order_choose_strategy))
                throw std::invalid_argument("Invalid skill order choose strategy: " + skill_order_choose_strategy);
            if (skill_order_choose_strategy == "average")
                config.liveSkillOrder = LiveSkillOrder::average;
            else if (skill_order_choose_strategy == "max")
                config.liveSkillOrder = LiveSkillOrder::best;
            else if (skill_order_choose_strategy == "min")
                config.liveSkillOrder = LiveSkillOrder::worst;
            else if (skill_order_choose_strategy == "specific")
                config.liveSkillOrder = LiveSkillOrder::specific;

            // specific skill order
            if (pyoptions.specific_skill_order.has_value()) {
                if (skill_order_choose_strategy != "specific")
                    throw std::invalid_argument("specific_skill_order is only valid when skill_order_choose_strategy is specific.");
                auto specific_skill_order = pyoptions.specific_skill_order.value();
                if (int(specific_skill_order.size()) != config.member)
                    throw std::invalid_argument("specific_skill_order size must equal to member count.");
                for (const auto& skill_index : specific_skill_order) {
                    if (skill_index < 0 || skill_index >= config.member)
                        throw std::invalid_argument("Invalid specific skill order index: " + std::to_string(skill_index));
                }
                config.specificSkillOrder = specific_skill_order;
            } else {
                if (skill_order_choose_strategy == "specific")
                    throw std::invalid_argument("specific_skill_order is required when skill_order_choose_strategy is specific.");
            }

            // 谱面精算与微操
            MicroTimingConfig micro_timing{};
            if (pyoptions.micro_options.has_value()) {
                const auto& micro = pyoptions.micro_options.value();
                config.microTiming = micro.enabled.value_or(false);
                micro_timing.fps = micro.fps.value_or(micro_timing.fps);
                micro_timing.hitSigmaMs = micro.hit_sigma_ms.value_or(micro_timing.hitSigmaMs);
                micro_timing.hitBiasMs = micro.hit_bias_ms.value_or(micro_timing.hitBiasMs);
                micro_timing.successRate = micro.success_rate;
                validateMicroTiming(micro_timing);
            }
            if (pyoptions.music_chart.has_value() && config.target != RecommendTarget::Mysekai) {
                // 谱面用不了时退回歌曲数据的系数，原因写进结果
                try {
                    config.chartScorer = loadChartScorer(
                        *options.dataProvider.masterData, config.musicId, config.musicDiff,
                        pyoptions.music_chart.value(), micro_timing
                    );
                } catch (const ChartError& e) {
                    options.chartError = e;
                }
            }

            // timeout
            if (pyoptions.timeout_ms.has_value()) {
                config.timeout_ms = pyoptions.timeout_ms.value();
                if (config.timeout_ms < 0)
                    throw std::invalid_argument("Invalid timeout: " + std::to_string(config.timeout_ms));
            }

            // card config
            auto card_config_map = std::map<std::string, std::optional<PyCardConfig>>{
                {"rarity_1", pyoptions.rarity_1_config},
                {"rarity_2", pyoptions.rarity_2_config},
                {"rarity_3", pyoptions.rarity_3_config},
                {"rarity_birthday", pyoptions.rarity_birthday_config},
                {"rarity_4", pyoptions.rarity_4_config}
            };
            for (const auto& [key, value] : card_config_map) {
                auto card_config = CardConfig();
                if (value.has_value()) {
                    apply_py_card_config(card_config, value.value());
                }
                config.cardConfig[mapEnum(EnumMap::cardRarityType, key)] = card_config;
            }

            // single card config
            if (pyoptions.single_card_configs.has_value()) {
                for (const auto& card_config : pyoptions.single_card_configs.value()) {
                    auto cfg = CardConfig();
                    apply_py_card_config(cfg, card_config);
                    config.singleCardConfig[card_config.card_id] = cfg;
                }
            }
            if (pyoptions.support_master_max.has_value())
                config.supportMasterMax = pyoptions.support_master_max.value();
            if (pyoptions.support_skill_max.has_value())
                config.supportSkillMax = pyoptions.support_skill_max.value();

            // sa config
            if (algorithm == "sa" && pyoptions.sa_options.has_value()) {
                auto sa_options = pyoptions.sa_options.value();

                if (sa_options.run_num.has_value())
                    config.saRunCount = sa_options.run_num.value();
                if (config.saRunCount < 1)
                    throw std::invalid_argument("Invalid sa run count: " + std::to_string(config.saRunCount));

                if (sa_options.seed.has_value())
                    config.saSeed = sa_options.seed.value();

                if (sa_options.max_iter.has_value())
                    config.saMaxIter = sa_options.max_iter.value();
                if (config.saMaxIter < 1)
                    throw std::invalid_argument("Invalid sa max iter: " + std::to_string(config.saMaxIter));

                if (sa_options.max_no_improve_iter.has_value())
                    config.saMaxIterNoImprove = sa_options.max_no_improve_iter.value();
                if (config.saMaxIterNoImprove < 1)
                    throw std::invalid_argument("Invalid sa max no improve iter: " + std::to_string(config.saMaxIterNoImprove));

                if (sa_options.time_limit_ms.has_value())
                    config.saMaxTimeMs = sa_options.time_limit_ms.value();
                if (config.saMaxTimeMs < 0)
                    throw std::invalid_argument("Invalid sa max time ms: " + std::to_string(config.saMaxTimeMs));

                if (sa_options.start_temprature.has_value())
                    config.saStartTemperature = sa_options.start_temprature.value();
                if (!std::isfinite(config.saStartTemperature) || config.saStartTemperature < 0)
                    throw std::invalid_argument("Invalid sa start temperature: " + std::to_string(config.saStartTemperature));

                if (sa_options.cooling_rate.has_value())
                    config.saCoolingRate = sa_options.cooling_rate.value();
                if (!std::isfinite(config.saCoolingRate) || config.saCoolingRate < 0 || config.saCoolingRate > 1)
                    throw std::invalid_argument("Invalid sa cooling rate: " + std::to_string(config.saCoolingRate));

                if (sa_options.debug.has_value())
                    config.saDebug = sa_options.debug.value();
            }

            // ga config
            if (pyoptions.ga_options.has_value()) {
                auto ga_options = pyoptions.ga_options.value();

                if (ga_options.seed.has_value())
                    config.gaSeed = ga_options.seed.value();
                
                if (ga_options.debug.has_value())
                    config.gaDebug = ga_options.debug.value();

                if (ga_options.max_iter.has_value())
                    config.gaMaxIter = ga_options.max_iter.value();
                if (config.gaMaxIter < 1)
                    throw std::invalid_argument("Invalid ga max iter: " + std::to_string(config.gaMaxIter));

                if (ga_options.max_no_improve_iter.has_value())
                    config.gaMaxIterNoImprove = ga_options.max_no_improve_iter.value();
                if (config.gaMaxIterNoImprove < 1)
                    throw std::invalid_argument("Invalid ga max no improve iter: " + std::to_string(config.gaMaxIterNoImprove));

                if (ga_options.pop_size.has_value())
                    config.gaPopSize = ga_options.pop_size.value();
                if (config.gaPopSize < 1 || config.gaPopSize > MAX_GA_POP_SIZE)
                    throw std::invalid_argument("Invalid ga pop size: " + std::to_string(config.gaPopSize));

                if (ga_options.parent_size.has_value())
                    config.gaParentSize = ga_options.parent_size.value();
                if (config.gaParentSize < 1 || config.gaParentSize > config.gaPopSize)
                    throw std::invalid_argument("Invalid ga parent size: " + std::to_string(config.gaParentSize));

                if (ga_options.elite_size.has_value())
                    config.gaEliteSize = ga_options.elite_size.value();
                if (config.gaEliteSize < 0 || config.gaEliteSize > config.gaPopSize)
                    throw std::invalid_argument("Invalid ga elite size: " + std::to_string(config.gaEliteSize));

                if (ga_options.crossover_rate.has_value())
                    config.gaCrossoverRate = ga_options.crossover_rate.value();
                if (!std::isfinite(config.gaCrossoverRate) || config.gaCrossoverRate < 0 || config.gaCrossoverRate > 1)
                    throw std::invalid_argument("Invalid ga crossover rate: " + std::to_string(config.gaCrossoverRate));

                if (ga_options.base_mutation_rate.has_value())
                    config.gaBaseMutationRate = ga_options.base_mutation_rate.value();
                if (!std::isfinite(config.gaBaseMutationRate) || config.gaBaseMutationRate < 0 || config.gaBaseMutationRate > 1)
                    throw std::invalid_argument("Invalid ga base mutation rate: " + std::to_string(config.gaBaseMutationRate));

                if (ga_options.no_improve_iter_to_mutation_rate.has_value())
                    config.gaNoImproveIterToMutationRate = ga_options.no_improve_iter_to_mutation_rate.value();
                check_finite(config.gaNoImproveIterToMutationRate, "ga no improve iter to mutation rate");
            }

            options.config = config;
        }
        return options;
    }

    PyDeckRecommendResult construct_result_to_py(const std::vector<RecommendDeck>& result) const {
        auto ret = PyDeckRecommendResult();
        for (const auto& deck : result) {
            auto py_deck = PyRecommendDeck();
            py_deck.score = deck.score;
            py_deck.live_score = deck.liveScore;
            py_deck.mysekai_event_point = deck.mysekaiEventPoint;
            py_deck.total_power = deck.power.total;
            py_deck.base_power = deck.power.base;
            py_deck.area_item_bonus_power = deck.power.areaItemBonus;
            py_deck.character_bonus_power = deck.power.characterBonus;
            py_deck.honor_bonus_power = deck.power.honorBonus;
            py_deck.fixture_bonus_power = deck.power.fixtureBonus;
            py_deck.gate_bonus_power = deck.power.gateBonus;
            py_deck.event_bonus_rate = deck.eventBonus.value_or(0);
            py_deck.support_deck_bonus_rate = deck.supportDeckBonus.value_or(0);
            py_deck.multi_live_score_up = deck.multiLiveScoreUp;
            if (deck.chartScore.has_value()) {
                py_deck.chart_score = PyChartScore{
                    .score = deck.chartScore->score,
                    .score_min = deck.chartScore->scoreMin,
                    .score_max = deck.chartScore->scoreMax,
                    .micro_score = deck.chartScore->microScore,
                    .micro_score_max = deck.chartScore->microScoreMax,
                };
            }
            if (deck.supportDeckCards.has_value()) {
                for (const auto& card : deck.supportDeckCards.value()) {
                    py_deck.support_deck_cards.push_back(PyRecommendSupportDeckCard{
                        .card_id = card.cardId,
                        .bonus = card.supportDeckBonus.value_or(0.0),
                        .skill_level = card.skillLevel,
                        .master_rank = card.masterRank,
                        .level = card.level,
                        .after_training = card.afterTraining,
                        .default_image = mappedEnumToString(EnumMap::defaultImage, card.defaultImage),
                    });
                }
            }

            for (const auto& card : deck.cards) {
                auto py_card = PyRecommendCard();
                py_card.card_id = card.cardId;
                py_card.total_power = card.power.total;
                py_card.base_power = card.power.base;
                py_card.event_bonus_rate = card.eventBonus.value_or(0);
                py_card.master_rank = card.masterRank;
                py_card.level = card.level;
                py_card.skill_level = card.skillLevel;
                py_card.skill_score_up = card.skill.scoreUp;
                py_card.skill_life_recovery = card.skill.lifeRecovery;
                py_card.episode1_read = card.episode1Read;
                py_card.episode2_read = card.episode2Read;
                py_card.after_training = card.afterTraining;
                py_card.default_image = mappedEnumToString(EnumMap::defaultImage, card.defaultImage);
                py_card.has_canvas_bonus = card.hasCanvasBonus;
                py_deck.cards.push_back(py_card);
            }

            ret.decks.push_back(py_deck);
        }
        return ret;
    }

public:

    SekaiDeckRecommend() = default;

    SekaiDeckRecommend(const SekaiDeckRecommend& other) {
        std::shared_lock<std::shared_mutex> lock(other.engine_mutex);
        region_masterdata = other.region_masterdata;
        region_musicmetas = other.region_musicmetas;
    }

    SekaiDeckRecommend& operator=(const SekaiDeckRecommend&) = delete;
    SekaiDeckRecommend(SekaiDeckRecommend&&) = delete;
    SekaiDeckRecommend& operator=(SekaiDeckRecommend&&) = delete;
    ~SekaiDeckRecommend() = default;

    // update_*均先加载到新对象、成功后再替换：加载失败时该区服保留原数据，不会留下半加载状态。
    // 加载仍在写锁内进行，与之前一样和并发的recommend互斥

    // 从指定目录更新区服masterdata数据
    void update_masterdata(const std::string& base_dir, const std::string& region) {
        std::unique_lock<std::shared_mutex> lock(engine_mutex);
        if (!REGION_ENUM_MAP.count(region)) 
            throw std::invalid_argument("Invalid region: " + region);
        check_master_data_dir_sizes(base_dir);
        auto masterData = std::make_shared<MasterData>();
        masterData->loadFromFiles(base_dir);
        region_masterdata[REGION_ENUM_MAP.at(region)] = std::move(masterData);
    }

    // 从指定string的dict更新区服masterdata数据
    void update_masterdata_from_strings(const py::dict& dict, const std::string& region) {
        std::unique_lock<std::shared_mutex> lock(engine_mutex);
        if (!REGION_ENUM_MAP.count(region)) 
            throw std::invalid_argument("Invalid region: " + region);
        std::map<std::string, std::string> data;
        for (const auto& item : dict) {
            std::string key = item.first.cast<std::string>();
            data[key] = item.second.cast<std::string>();
            check_input_size(data[key].size(), MAX_MASTER_DATA_FILE_BYTES, "master data string " + key);
        }
        auto masterData = std::make_shared<MasterData>();
        masterData->loadFromStrings(data);
        region_masterdata[REGION_ENUM_MAP.at(region)] = std::move(masterData);
    }

    // 从指定文件更新区服musicmetas数据
    void update_musicmetas(const std::string& file_path, const std::string& region) {
        std::unique_lock<std::shared_mutex> lock(engine_mutex);
        if (!REGION_ENUM_MAP.count(region)) 
            throw std::invalid_argument("Invalid region: " + region);
        check_file_size(file_path, MAX_MUSIC_METAS_BYTES, "music metas file");
        auto musicMetas = std::make_shared<MusicMetas>();
        musicMetas->loadFromFile(file_path);
        region_musicmetas[REGION_ENUM_MAP.at(region)] = std::move(musicMetas);
    }

    // 从指定string更新区服musicmetas数据
    void update_musicmetas_from_string(const std::string& s, const std::string& region) {
        std::unique_lock<std::shared_mutex> lock(engine_mutex);
        if (!REGION_ENUM_MAP.count(region)) 
            throw std::invalid_argument("Invalid region: " + region);
        check_input_size(s.size(), MAX_MUSIC_METAS_BYTES, "music metas string");
        auto musicMetas = std::make_shared<MusicMetas>();
        musicMetas->loadFromString(s);
        region_musicmetas[REGION_ENUM_MAP.at(region)] = std::move(musicMetas);
    }

    std::vector<PyRecommendSupportDeckCard> get_world_bloom_support_cards(const PyDeckRecommendOptions& pyoptions) const {
        Region region = get_region_from_py(pyoptions.region);
        auto regionData = snapshot_region_data(region, pyoptions.region.value(), false);

        auto userdata = load_user_data_from_py(pyoptions, true);

        int eventId = 0;
        if (pyoptions.event_id.has_value()) {
            eventId = pyoptions.event_id.value();
        } else if (pyoptions.world_bloom_finale_turn.has_value()) {
            int turn = pyoptions.world_bloom_finale_turn.value();
            if (turn < 2 || turn > 3)
                throw std::invalid_argument("Invalid world bloom finale turn: " + std::to_string(turn));
            eventId = turn == 2
                ? legacyWorldBloom2FinaleEventId
                : regionData.masterData->getWorldBloomFakeFinaleEventId(turn);
        } else if (pyoptions.world_bloom_event_turn.has_value()) {
            int turn = pyoptions.world_bloom_event_turn.value();
            if (turn < 1 || turn > 3)
                throw std::invalid_argument("Invalid world bloom event turn: " + std::to_string(turn));
            if (turn == 3) {
                if (!pyoptions.world_bloom_character_id.has_value())
                    throw std::invalid_argument("world_bloom_character_id is required for world bloom 3 fake event.");
                int part = regionData.masterData->getWorldBloom3PartByCharacterId(pyoptions.world_bloom_character_id.value());
                eventId = regionData.masterData->getWorldBloomFakeEventId(turn, part);
            } else {
                if (!pyoptions.event_unit.has_value())
                    throw std::invalid_argument("event_unit is required for world bloom fake event.");
                if (!VALID_UNIT_TYPES.count(pyoptions.event_unit.value()))
                    throw std::invalid_argument("Invalid event unit: " + pyoptions.event_unit.value());
                eventId = regionData.masterData->getWorldBloomFakeEventId(
                    turn,
                    mapEnum(EnumMap::unit, pyoptions.event_unit.value())
                );
            }
        } else {
            throw std::invalid_argument("event_id, world_bloom_event_turn, or world_bloom_finale_turn is required.");
        }

        int characterId = 0;
        if (pyoptions.world_bloom_character_id.has_value()) {
            characterId = pyoptions.world_bloom_character_id.value();
        } else if (pyoptions.forcedLeaderCharacterId.has_value()) {
            characterId = pyoptions.forcedLeaderCharacterId.value();
        }
        if (characterId == 0)
            throw std::invalid_argument("world_bloom_character_id or forcedLeaderCharacterId is required.");
        if (characterId < 1 || characterId > 26)
            throw std::invalid_argument("Invalid world_bloom_character_id or forcedLeaderCharacterId: " + std::to_string(characterId));

        DataProvider dataProvider{
            region,
            regionData.masterData,
            userdata,
            regionData.musicMetas,
        };
        dataProvider.init();

        bool filterOtherUnit = pyoptions.filter_other_unit.value_or(false);

        CardCalculator cardCalculator(dataProvider);
        std::vector<PyRecommendSupportDeckCard> result{};
        for (const auto& card : userdata->userCards) {
            auto supportCard = cardCalculator.getSupportDeckCard(
                card,
                eventId,
                characterId,
                pyoptions.support_master_max.value_or(false),
                pyoptions.support_skill_max.value_or(false),
                !filterOtherUnit
            );
            result.push_back(PyRecommendSupportDeckCard{
                .card_id = supportCard.cardId,
                .bonus = supportCard.bonus,
                .skill_level = supportCard.skillLevel,
                .master_rank = supportCard.masterRank,
                .level = supportCard.level,
                .after_training = supportCard.afterTraining,
                .default_image = mappedEnumToString(EnumMap::defaultImage, supportCard.defaultImage),
            });
        }
        std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
            return std::tuple(a.bonus, -a.card_id) > std::tuple(b.bonus, -b.card_id);
        });
        return result;
    }

    py::list recommend_area_items(
        const PyDeckRecommendOptions& pyoptions,
        const std::vector<int>& card_ids
    ) const {
        auto dataProvider = construct_data_provider_from_py(pyoptions, true, false);
        dataProvider.init();
        auto multiUnitEval = parse_multi_unit_bonus_evaluation(pyoptions.multi_unit_bonus_evaluation);
        AreaItemRecommend recommend(dataProvider);
        auto result = recommend.recommendAreaItem(card_ids, multiUnitEval);

        py::list ret;
        for (const auto& item : result) {
            ret.append(recommend_area_item_to_py(item));
        }
        return ret;
    }

    py::list recommend_music(
        const PyDeckRecommendOptions& pyoptions,
        const PyRecommendDeck& deck
    ) const {
        auto dataProvider = construct_data_provider_from_py(pyoptions, false, true);
        int liveType = get_live_type_from_py(pyoptions);
        int eventType = get_event_type_from_py(pyoptions, dataProvider);
        if (eventType == Enums::EventType::cheerful && liveType == Enums::LiveType::multi_live) {
            liveType = Enums::LiveType::cheerful_live;
        }
        auto liveSkillOrder = get_live_skill_order_from_py(pyoptions);
        auto specificSkillOrder = pyoptions.specific_skill_order;
        if (liveSkillOrder == LiveSkillOrder::specific && !specificSkillOrder.has_value()) {
            throw std::invalid_argument("specific_skill_order is required when skill_order_choose_strategy is specific.");
        }
        if (pyoptions.multi_live_teammate_score_up.has_value() && !Enums::LiveType::isMulti(liveType))
            throw std::invalid_argument("multi_live_teammate_score_up is only valid for multi live.");
        if (pyoptions.multi_live_teammate_power.has_value() && !Enums::LiveType::isMulti(liveType))
            throw std::invalid_argument("multi_live_teammate_power is only valid for multi live.");
        if (pyoptions.multi_live_teammate_score_up.has_value())
            check_int_range(pyoptions.multi_live_teammate_score_up.value(), 0, 1000, "multi live teammate score up");
        if (pyoptions.multi_live_teammate_power.has_value())
            check_int_range(pyoptions.multi_live_teammate_power.value(), 0, 10000000, "multi live teammate power");

        MusicRecommend recommend(dataProvider);
        auto result = recommend.recommendMusic(
            deck_detail_from_py(deck),
            liveType,
            eventType,
            liveSkillOrder,
            specificSkillOrder,
            pyoptions.multi_live_teammate_score_up,
            pyoptions.multi_live_teammate_power
        );

        py::list ret;
        for (const auto& music : result) {
            ret.append(recommend_music_to_py(music));
        }
        return ret;
    }

    py::dict calculate_exact_live(
        const std::string& region,
        int power,
        const std::vector<double>& skills,
        const std::string& live_type,
        const std::string& music_score_json,
        int multi_sum_power = 0,
        const std::optional<std::string>& fever_music_score_json = std::nullopt,
        std::optional<int> play_level = std::nullopt
    ) const {
        if (!REGION_ENUM_MAP.count(region))
            throw std::invalid_argument("Invalid region: " + region);
        Region regionEnum = REGION_ENUM_MAP.at(region);
        auto regionData = snapshot_region_data(regionEnum, region, false);
        if (!VALID_LIVE_TYPES.count(live_type) || live_type == "mysekai")
            throw std::invalid_argument("Invalid live type: " + live_type);
        // 与wasm一致：综合力必须为正；上限避免内部power*5溢出
        if (power <= 0) throw std::invalid_argument("power must be positive.");
        check_int_range(power, 1, MAX_DECK_POWER, "power");
        for (double skill : skills)
            check_finite(skill, "skill");
        if (play_level.has_value())
            check_int_range(*play_level, 1, MAX_PLAY_LEVEL, "play_level");
        check_input_size(music_score_json.size(), MAX_MUSIC_SCORE_BYTES, "music score");
        if (fever_music_score_json.has_value())
            check_input_size(fever_music_score_json->size(), MAX_MUSIC_SCORE_BYTES, "fever music score");

        DataProvider dataProvider{
            regionEnum,
            regionData.masterData,
            std::make_shared<UserData>(),
            regionData.musicMetas,
        };
        auto musicScore = MusicScore::fromJsonString(music_score_json);
        std::optional<MusicScore> feverMusicScore = std::nullopt;
        if (fever_music_score_json.has_value() && !fever_music_score_json->empty()) {
            feverMusicScore = MusicScore::fromJsonString(fever_music_score_json.value());
        }
        LiveExactCalculator calculator(dataProvider);
        auto detail = calculator.calculate(
            power,
            skills,
            mapEnum(EnumMap::liveType, live_type),
            musicScore,
            multi_sum_power,
            feverMusicScore,
            play_level
        );
        return live_exact_detail_to_py(detail);
    }

    PyDeckRecommendResult run_recommend(DeckRecommendOptions& options) {
        // cost_ms只计算法搜索本身，不含options构建与结果转换
        auto searchStart = std::chrono::steady_clock::now();
        std::vector<RecommendDeck> result;

        if (options.config.target == RecommendTarget::Mysekai) {
            MysekaiDeckRecommend mysekaiDeckRecommend(options.dataProvider);
            result = mysekaiDeckRecommend.recommendMysekaiDeck(
                options.eventId,
                options.config,
                options.worldBloomCharacterId
            );
        } else if (Enums::LiveType::isChallenge(options.liveType)) {
            ChallengeLiveDeckRecommend challengeLiveDeckRecommend(options.dataProvider);
            result = challengeLiveDeckRecommend.recommendChallengeLiveDeck(
                options.liveType,
                options.challengeLiveCharacterId,
                options.config
            );
        } else {
            EventDeckRecommend eventDeckRecommend(options.dataProvider);
            result = eventDeckRecommend.recommendEventDeck(
                options.eventId,
                options.liveType,
                options.config,
                options.worldBloomCharacterId
            );
        }

        double costMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - searchStart).count();

        auto ret = construct_result_to_py(result);
        ret.cost_ms = costMs;
        if (options.chartError.has_value()) {
            ret.chart_error = options.chartError->what();
            ret.chart_error_code = options.chartError->code();
        }
        const auto& config = options.config;
        if (config.chartScorer) {
            ret.score_source = "chart";
            if (config.microTiming && !Enums::LiveType::isAuto(options.liveType)) {
                const bool multi = Enums::LiveType::isMulti(options.liveType);
                for (const auto& point : config.chartScorer->getMicroPoints()) {
                    ret.micro_points.push_back(PyMicroPoint{
                        .time = point.time,
                        .note_type = point.noteType,
                        .critical = point.critical,
                        .skill_index = point.skillSlot,
                        .aim_ms = point.aimMs,
                        .earliest_ms = point.earliestMs,
                        .latest_ms = point.latestMs,
                        .success_rate = point.successRate,
                        .skill_score = multi ? point.skillScoreMulti : point.skillScore,
                    });
                }
            }
        }
        return ret;
    }

    // 推荐卡组
    PyDeckRecommendResult recommend(const PyDeckRecommendOptions& pyoptions) {
        auto options = construct_options_from_py(pyoptions);
        return run_recommend(options);
    }

    // 批量推荐：一次调用提交多个options（不同算法/歌曲/目标皆可），
    // 引擎内部并行执行并按输入顺序返回。开启DECK_ENGINE_THREADS（或
    // set_engine_thread_count）后各项真正并行；parallelFor的嵌套守卫
    // 会让各项内部的并行阶段自动退化为串行，避免线程超订。
    std::vector<PyDeckRecommendResult> recommend_batch(const std::vector<PyDeckRecommendOptions>& pyoptionsList) {
        std::vector<DeckRecommendOptions> optionsList{};
        optionsList.reserve(pyoptionsList.size());
        for (std::size_t i = 0; i < pyoptionsList.size(); ++i) {
            try {
                optionsList.push_back(construct_options_from_py(pyoptionsList[i]));
            } catch (const std::exception& e) {
                throw std::invalid_argument("batch item " + std::to_string(i) + ": " + e.what());
            }
        }

        std::vector<PyDeckRecommendResult> results(optionsList.size());
        std::vector<std::string> errors(optionsList.size());
        parallelFor(optionsList.size(), [&](std::size_t i) {
            try {
                results[i] = run_recommend(optionsList[i]);
            } catch (const std::exception& e) {
                errors[i] = e.what();
            }
        }, 1);
        for (std::size_t i = 0; i < errors.size(); ++i) {
            if (!errors[i].empty()) {
                throw std::runtime_error("batch item " + std::to_string(i) + " failed: " + errors[i]);
            }
        }
        return results;
    }

};


PYBIND11_MODULE(sekai_deck_recommend, m) {
    m.doc() = "pybind11 sekai_deck_recommend plugin";

    m.def("init_data_path", &init_data_path);

    py::class_<PyUserData>(m, "DeckRecommendUserData")
        .def(py::init<>())
        .def(py::init<const PyUserData&>())
        .def("load_from_file", &PyUserData::load_from_file)
        .def("load_from_bytes", &PyUserData::load_from_bytes);

    py::class_<PyCardConfig>(m, "DeckRecommendCardConfig")
        .def(py::init<>())
        .def(py::init<const PyCardConfig&>())
        .def("to_dict", &PyCardConfig::to_dict)
        .def_static("from_dict", &PyCardConfig::from_dict)
        .def_readwrite("disable", &PyCardConfig::disable)
        .def_readwrite("level_max", &PyCardConfig::level_max)
        .def_readwrite("episode_read", &PyCardConfig::episode_read)
        .def_readwrite("master_max", &PyCardConfig::master_max)
        .def_readwrite("skill_max", &PyCardConfig::skill_max)
        .def_readwrite("canvas", &PyCardConfig::canvas)
        .def_readwrite("level", &PyCardConfig::level)
        .def_readwrite("skill_level", &PyCardConfig::skill_level)
        .def_readwrite("master_rank", &PyCardConfig::master_rank)
        .def_readwrite("episode_read_count", &PyCardConfig::episode_read_count);

    py::class_<PySingleCardConfig>(m, "DeckRecommendSingleCardConfig")
        .def(py::init<>())
        .def(py::init<const PySingleCardConfig&>())
        .def("to_dict", &PySingleCardConfig::to_dict)
        .def_static("from_dict", &PySingleCardConfig::from_dict)
        .def_readwrite("card_id", &PySingleCardConfig::card_id)
        .def_readwrite("disable", &PySingleCardConfig::disable)
        .def_readwrite("level_max", &PySingleCardConfig::level_max)
        .def_readwrite("episode_read", &PySingleCardConfig::episode_read)
        .def_readwrite("master_max", &PySingleCardConfig::master_max)
        .def_readwrite("skill_max", &PySingleCardConfig::skill_max)
        .def_readwrite("canvas", &PySingleCardConfig::canvas)
        .def_readwrite("level", &PySingleCardConfig::level)
        .def_readwrite("skill_level", &PySingleCardConfig::skill_level)
        .def_readwrite("master_rank", &PySingleCardConfig::master_rank)
        .def_readwrite("episode_read_count", &PySingleCardConfig::episode_read_count);

    py::class_<PySaOptions>(m, "DeckRecommendSaOptions")
        .def(py::init<>())
        .def(py::init<const PySaOptions&>())
        .def("to_dict", &PySaOptions::to_dict)
        .def_static("from_dict", &PySaOptions::from_dict)
        .def_readwrite("run_num", &PySaOptions::run_num)
        .def_readwrite("seed", &PySaOptions::seed)
        .def_readwrite("max_iter", &PySaOptions::max_iter)
        .def_readwrite("max_no_improve_iter", &PySaOptions::max_no_improve_iter)
        .def_readwrite("time_limit_ms", &PySaOptions::time_limit_ms)
        .def_readwrite("start_temprature", &PySaOptions::start_temprature)
        .def_readwrite("cooling_rate", &PySaOptions::cooling_rate)
        .def_readwrite("debug", &PySaOptions::debug);

    py::class_<PyGaOptions>(m, "DeckRecommendGaOptions")
        .def(py::init<>())
        .def(py::init<const PyGaOptions&>())
        .def("to_dict", &PyGaOptions::to_dict)
        .def_static("from_dict", &PyGaOptions::from_dict)
        .def_readwrite("seed", &PyGaOptions::seed)
        .def_readwrite("debug", &PyGaOptions::debug)
        .def_readwrite("max_iter", &PyGaOptions::max_iter)
        .def_readwrite("max_no_improve_iter", &PyGaOptions::max_no_improve_iter)
        .def_readwrite("pop_size", &PyGaOptions::pop_size)
        .def_readwrite("parent_size", &PyGaOptions::parent_size)
        .def_readwrite("elite_size", &PyGaOptions::elite_size)
        .def_readwrite("crossover_rate", &PyGaOptions::crossover_rate)
        .def_readwrite("base_mutation_rate", &PyGaOptions::base_mutation_rate)
        .def_readwrite("no_improve_iter_to_mutation_rate", &PyGaOptions::no_improve_iter_to_mutation_rate);
    
    py::class_<PyMicroOptions>(m, "DeckRecommendMicroOptions")
        .def(py::init<>())
        .def(py::init<const PyMicroOptions&>())
        .def("to_dict", &PyMicroOptions::to_dict)
        .def_static("from_dict", &PyMicroOptions::from_dict)
        .def_readwrite("enabled", &PyMicroOptions::enabled)
        .def_readwrite("fps", &PyMicroOptions::fps)
        .def_readwrite("hit_sigma_ms", &PyMicroOptions::hit_sigma_ms)
        .def_readwrite("hit_bias_ms", &PyMicroOptions::hit_bias_ms)
        .def_readwrite("success_rate", &PyMicroOptions::success_rate);

    py::class_<PyDeckRecommendOptions>(m, "DeckRecommendOptions")
        .def(py::init<>())
        .def(py::init<const PyDeckRecommendOptions&>())
        .def("to_dict", &PyDeckRecommendOptions::to_dict)
        .def_static("from_dict", &PyDeckRecommendOptions::from_dict)
        .def_readwrite("target", &PyDeckRecommendOptions::target)
        .def_readwrite("algorithm", &PyDeckRecommendOptions::algorithm)
        .def_readwrite("region", &PyDeckRecommendOptions::region)
        .def_readwrite("user_data_file_path", &PyDeckRecommendOptions::user_data_file_path)
        .def_readwrite("user_data_str", &PyDeckRecommendOptions::user_data_str)
        .def_readwrite("user_data", &PyDeckRecommendOptions::user_data)
        .def_readwrite("live_type", &PyDeckRecommendOptions::live_type)
        .def_readwrite("music_id", &PyDeckRecommendOptions::music_id)
        .def_readwrite("music_diff", &PyDeckRecommendOptions::music_diff)
        .def_readwrite("event_id", &PyDeckRecommendOptions::event_id)
        .def_readwrite("event_me_unit", &PyDeckRecommendOptions::event_me_unit)
        .def_readwrite("event_attr", &PyDeckRecommendOptions::event_attr)
        .def_readwrite("event_unit", &PyDeckRecommendOptions::event_unit)
        .def_readwrite("event_type", &PyDeckRecommendOptions::event_type)
        .def_readwrite("world_bloom_event_turn", &PyDeckRecommendOptions::world_bloom_event_turn)
        .def_readwrite("world_bloom_finale_turn", &PyDeckRecommendOptions::world_bloom_finale_turn)
        .def_readwrite("world_bloom_character_id", &PyDeckRecommendOptions::world_bloom_character_id)
        .def_readwrite("challenge_live_character_id", &PyDeckRecommendOptions::challenge_live_character_id)
        .def_readwrite("limit", &PyDeckRecommendOptions::limit)
        .def_readwrite("member", &PyDeckRecommendOptions::member)
        .def_readwrite("timeout_ms", &PyDeckRecommendOptions::timeout_ms)
        .def_readwrite("rarity_1_config", &PyDeckRecommendOptions::rarity_1_config)
        .def_readwrite("rarity_2_config", &PyDeckRecommendOptions::rarity_2_config)
        .def_readwrite("rarity_3_config", &PyDeckRecommendOptions::rarity_3_config)
        .def_readwrite("rarity_birthday_config", &PyDeckRecommendOptions::rarity_birthday_config)
        .def_readwrite("rarity_4_config", &PyDeckRecommendOptions::rarity_4_config)
        .def_readwrite("single_card_configs", &PyDeckRecommendOptions::single_card_configs)
        .def_readwrite("support_master_max", &PyDeckRecommendOptions::support_master_max)
        .def_readwrite("support_skill_max", &PyDeckRecommendOptions::support_skill_max)
        .def_readwrite("filter_other_unit", &PyDeckRecommendOptions::filter_other_unit)
        .def_readwrite("fixed_cards", &PyDeckRecommendOptions::fixed_cards)
        .def_readwrite("fixed_characters", &PyDeckRecommendOptions::fixed_characters)
        .def_readwrite("forcedLeaderCharacterId", &PyDeckRecommendOptions::forcedLeaderCharacterId)
        .def_readwrite("target_bonus_list", &PyDeckRecommendOptions::target_bonus_list)
        .def_readwrite("custom_bonus_character_ids", &PyDeckRecommendOptions::custom_bonus_character_ids)
        .def_readwrite("custom_bonus_attr", &PyDeckRecommendOptions::custom_bonus_attr)
        .def_readwrite("custom_bonus_character_support_units", &PyDeckRecommendOptions::custom_bonus_character_support_units)
        .def_readwrite("skill_reference_choose_strategy", &PyDeckRecommendOptions::skill_reference_choose_strategy)
        .def_readwrite("keep_after_training_state", &PyDeckRecommendOptions::keep_after_training_state)
        .def_readwrite("multi_unit_bonus_evaluation", &PyDeckRecommendOptions::multi_unit_bonus_evaluation)
        .def_readwrite("multi_live_teammate_score_up", &PyDeckRecommendOptions::multi_live_teammate_score_up)
        .def_readwrite("multi_live_teammate_power", &PyDeckRecommendOptions::multi_live_teammate_power)
        .def_readwrite("best_skill_as_leader", &PyDeckRecommendOptions::best_skill_as_leader)
        .def_readwrite("multi_live_score_up_lower_bound", &PyDeckRecommendOptions::multi_live_score_up_lower_bound)
        .def_readwrite("skill_order_choose_strategy", &PyDeckRecommendOptions::skill_order_choose_strategy)
        .def_readwrite("specific_skill_order", &PyDeckRecommendOptions::specific_skill_order)
        .def_readwrite("music_chart", &PyDeckRecommendOptions::music_chart)
        .def_readwrite("micro_options", &PyDeckRecommendOptions::micro_options)
        .def_readwrite("sa_options", &PyDeckRecommendOptions::sa_options)
        .def_readwrite("ga_options", &PyDeckRecommendOptions::ga_options);

    py::class_<PyRecommendCard>(m, "RecommendCard")
        .def(py::init<>())
        .def(py::init<const PyRecommendCard&>())
        .def("to_dict", &PyRecommendCard::to_dict)
        .def_static("from_dict", &PyRecommendCard::from_dict)
        .def_readwrite("card_id", &PyRecommendCard::card_id)
        .def_readwrite("total_power", &PyRecommendCard::total_power)
        .def_readwrite("base_power", &PyRecommendCard::base_power)
        .def_readwrite("event_bonus_rate", &PyRecommendCard::event_bonus_rate)
        .def_readwrite("master_rank", &PyRecommendCard::master_rank)
        .def_readwrite("level", &PyRecommendCard::level)
        .def_readwrite("skill_level", &PyRecommendCard::skill_level)
        .def_readwrite("skill_score_up", &PyRecommendCard::skill_score_up)
        .def_readwrite("skill_life_recovery", &PyRecommendCard::skill_life_recovery)
        .def_readwrite("episode1_read", &PyRecommendCard::episode1_read)
        .def_readwrite("episode2_read", &PyRecommendCard::episode2_read)
        .def_readwrite("after_training", &PyRecommendCard::after_training)
        .def_readwrite("default_image", &PyRecommendCard::default_image)
        .def_readwrite("has_canvas_bonus", &PyRecommendCard::has_canvas_bonus);

    py::class_<PyRecommendSupportDeckCard>(m, "RecommendSupportDeckCard")
        .def(py::init<>())
        .def(py::init<const PyRecommendSupportDeckCard&>())
        .def("to_dict", &PyRecommendSupportDeckCard::to_dict)
        .def_static("from_dict", &PyRecommendSupportDeckCard::from_dict)
        .def_readwrite("card_id", &PyRecommendSupportDeckCard::card_id)
        .def_readwrite("bonus", &PyRecommendSupportDeckCard::bonus)
        .def_readwrite("skill_level", &PyRecommendSupportDeckCard::skill_level)
        .def_readwrite("master_rank", &PyRecommendSupportDeckCard::master_rank)
        .def_readwrite("level", &PyRecommendSupportDeckCard::level)
        .def_readwrite("after_training", &PyRecommendSupportDeckCard::after_training)
        .def_readwrite("default_image", &PyRecommendSupportDeckCard::default_image);

    py::class_<PyChartScore>(m, "ChartScore")
        .def(py::init<>())
        .def(py::init<const PyChartScore&>())
        .def("to_dict", &PyChartScore::to_dict)
        .def_static("from_dict", &PyChartScore::from_dict)
        .def_readwrite("score", &PyChartScore::score)
        .def_readwrite("score_min", &PyChartScore::score_min)
        .def_readwrite("score_max", &PyChartScore::score_max)
        .def_readwrite("micro_score", &PyChartScore::micro_score)
        .def_readwrite("micro_score_max", &PyChartScore::micro_score_max);

    py::class_<PyMicroPoint>(m, "MicroPoint")
        .def(py::init<>())
        .def(py::init<const PyMicroPoint&>())
        .def("to_dict", &PyMicroPoint::to_dict)
        .def_static("from_dict", &PyMicroPoint::from_dict)
        .def_readwrite("time", &PyMicroPoint::time)
        .def_readwrite("note_type", &PyMicroPoint::note_type)
        .def_readwrite("critical", &PyMicroPoint::critical)
        .def_readwrite("skill_index", &PyMicroPoint::skill_index)
        .def_readwrite("aim_ms", &PyMicroPoint::aim_ms)
        .def_readwrite("earliest_ms", &PyMicroPoint::earliest_ms)
        .def_readwrite("latest_ms", &PyMicroPoint::latest_ms)
        .def_readwrite("success_rate", &PyMicroPoint::success_rate)
        .def_readwrite("skill_score", &PyMicroPoint::skill_score);

    py::class_<PyRecommendDeck>(m, "RecommendDeck")
        .def(py::init<>())
        .def(py::init<const PyRecommendDeck&>())
        .def("to_dict", &PyRecommendDeck::to_dict)
        .def_static("from_dict", &PyRecommendDeck::from_dict)
        .def_readwrite("score", &PyRecommendDeck::score)
        .def_readwrite("live_score", &PyRecommendDeck::live_score)
        .def_readwrite("mysekai_event_point", &PyRecommendDeck::mysekai_event_point)
        .def_readwrite("total_power", &PyRecommendDeck::total_power)
        .def_readwrite("base_power", &PyRecommendDeck::base_power)
        .def_readwrite("area_item_bonus_power", &PyRecommendDeck::area_item_bonus_power)
        .def_readwrite("character_bonus_power", &PyRecommendDeck::character_bonus_power)
        .def_readwrite("honor_bonus_power", &PyRecommendDeck::honor_bonus_power)
        .def_readwrite("fixture_bonus_power", &PyRecommendDeck::fixture_bonus_power)
        .def_readwrite("gate_bonus_power", &PyRecommendDeck::gate_bonus_power)
        .def_readwrite("event_bonus_rate", &PyRecommendDeck::event_bonus_rate)
        .def_readwrite("support_deck_bonus_rate", &PyRecommendDeck::support_deck_bonus_rate)
        .def_readwrite("multi_live_score_up", &PyRecommendDeck::multi_live_score_up)
        .def_readwrite("chart_score", &PyRecommendDeck::chart_score)
        .def_readwrite("support_deck_cards", &PyRecommendDeck::support_deck_cards)
        .def_readwrite("cards", &PyRecommendDeck::cards);
    
    py::class_<PyDeckRecommendResult>(m, "DeckRecommendResult")
        .def(py::init<>())
        .def(py::init<const PyDeckRecommendResult&>())
        .def("to_dict", &PyDeckRecommendResult::to_dict)
        .def_static("from_dict", &PyDeckRecommendResult::from_dict)
        .def_readwrite("decks", &PyDeckRecommendResult::decks)
        .def_readwrite("cost_ms", &PyDeckRecommendResult::cost_ms)
        .def_readwrite("score_source", &PyDeckRecommendResult::score_source)
        .def_readwrite("chart_error", &PyDeckRecommendResult::chart_error)
        .def_readwrite("chart_error_code", &PyDeckRecommendResult::chart_error_code)
        .def_readwrite("micro_points", &PyDeckRecommendResult::micro_points);

    py::class_<SekaiDeckRecommend>(m, "SekaiDeckRecommend")
        .def(py::init<>())
        .def(py::init<const SekaiDeckRecommend&>())
        .def("update_masterdata", &SekaiDeckRecommend::update_masterdata)
        .def("update_masterdata_from_strings", &SekaiDeckRecommend::update_masterdata_from_strings)
        .def("update_musicmetas", &SekaiDeckRecommend::update_musicmetas)
        .def("update_musicmetas_from_string", &SekaiDeckRecommend::update_musicmetas_from_string)
        .def("get_world_bloom_support_cards", &SekaiDeckRecommend::get_world_bloom_support_cards)
        .def("recommend_area_items", &SekaiDeckRecommend::recommend_area_items)
        .def("recommend_music", &SekaiDeckRecommend::recommend_music)
        .def(
            "calculate_exact_live",
            &SekaiDeckRecommend::calculate_exact_live,
            py::arg("region"),
            py::arg("power"),
            py::arg("skills"),
            py::arg("live_type"),
            py::arg("music_score_json"),
            py::arg("multi_sum_power") = 0,
            py::arg("fever_music_score_json") = py::none(),
            py::arg("play_level") = py::none()
        )
        // 释放GIL前先在持有GIL时复制options：否则其他Python线程可在搜索期间改写同一个
        // DeckRecommendOptions对象（数据竞争）。recommend_batch的list参数在转换时已逐项复制
        .def("recommend", [](SekaiDeckRecommend& self, const PyDeckRecommendOptions& pyoptions) {
            PyDeckRecommendOptions optionsCopy = pyoptions;
            py::gil_scoped_release release;
            return self.recommend(optionsCopy);
        })
        .def("recommend_batch", &SekaiDeckRecommend::recommend_batch, py::call_guard<py::gil_scoped_release>());

    m.def("set_engine_thread_count", &setEngineThreadCount,
          "Set engine-internal parallelism (0 = use DECK_ENGINE_THREADS env, 1 = serial).");
}
