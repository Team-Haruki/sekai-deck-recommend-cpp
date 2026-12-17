// Native stand-in for <emscripten/val.h>, used only by fuzz/ and tools/sanitize/
// to compile src/sekai_deck_recommend_wasm.cpp without emsdk. It implements just
// the subset that binding uses: a JS object of {key: string}, Object.keys(),
// array indexing/length and JSON.stringify of strings.
#pragma once

#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace emscripten {

class val {
public:
    val() = default;

    static val object(std::map<std::string, std::string> fields) {
        val v;
        v.kind_ = Kind::Object;
        v.object_ = std::move(fields);
        return v;
    }
    static val string(std::string s) {
        val v;
        v.kind_ = Kind::String;
        v.string_ = std::move(s);
        return v;
    }
    static val global(const char* name) {
        val v;
        v.kind_ = Kind::Global;
        v.string_ = name;
        return v;
    }

    bool isString() const { return kind_ == Kind::String; }

    template <typename T>
    T as() const {
        if constexpr (std::is_same_v<T, std::string>) {
            if (kind_ != Kind::String) throw std::runtime_error("shim val: not a string");
            return string_;
        } else if constexpr (std::is_arithmetic_v<T>) {
            if (kind_ != Kind::Number) throw std::runtime_error("shim val: not a number");
            return static_cast<T>(number_);
        } else {
            static_assert(sizeof(T) == 0, "shim val: unsupported as<T>()");
        }
    }

    val operator[](const std::string& key) const {
        if (kind_ == Kind::Array && key == "length") {
            val v;
            v.kind_ = Kind::Number;
            v.number_ = static_cast<double>(array_.size());
            return v;
        }
        if (kind_ == Kind::Object) {
            auto it = object_.find(key);
            return it == object_.end() ? val{} : val::string(it->second);
        }
        return val{};
    }
    val operator[](const char* key) const { return (*this)[std::string(key)]; }
    val operator[](unsigned index) const {
        if (kind_ != Kind::Array || index >= array_.size()) return val{};
        return val::string(array_[index]);
    }
    val operator[](int index) const { return (*this)[static_cast<unsigned>(index)]; }

    template <typename R, typename... Args>
    R call(const char* method, Args&&... args) const {
        static_assert(std::is_same_v<R, val>, "shim val: call<R>() only returns val");
        std::string m(method);
        if (kind_ == Kind::Global && string_ == "Object" && m == "keys") {
            return keysOf(std::forward<Args>(args)...);
        }
        if (kind_ == Kind::Global && string_ == "JSON" && m == "stringify") {
            return stringify(std::forward<Args>(args)...);
        }
        throw std::runtime_error("shim val: unsupported call " + m);
    }

private:
    enum class Kind { Undefined, String, Number, Object, Array, Global };

    static val keysOf(const val& obj) {
        val v;
        v.kind_ = Kind::Array;
        for (const auto& [k, _] : obj.object_) v.array_.push_back(k);
        return v;
    }
    template <typename... Rest>
    static val keysOf(const val& obj, Rest&&...) { return keysOf(obj); }
    static val stringify(const val& v) {
        if (v.kind_ == Kind::String) return val::string(v.string_);
        throw std::runtime_error("shim val: JSON.stringify only supports strings");
    }
    template <typename... Rest>
    static val stringify(const val& v, Rest&&...) { return stringify(v); }

    Kind kind_ = Kind::Undefined;
    std::string string_;
    double number_ = 0;
    std::map<std::string, std::string> object_;
    std::vector<std::string> array_;
};

}  // namespace emscripten
