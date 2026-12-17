// Native stand-in for <emscripten/bind.h>: the EMSCRIPTEN_BINDINGS block of the
// wasm binding must compile, but nothing is registered natively.
#pragma once

#include <utility>

#include "emscripten/val.h"

namespace emscripten {

struct return_value_policy {
    struct take_ownership {};
};

template <typename F>
F optional_override(F f) {
    return f;
}

template <typename F, typename... Policies>
void function(const char*, F&&, Policies&&...) {}

template <typename T>
class class_ {
public:
    explicit class_(const char*) {}
    template <typename... Args>
    class_& constructor() {
        return *this;
    }
    template <typename F, typename... Policies>
    class_& function(const char*, F&&, Policies&&...) {
        return *this;
    }
};

}  // namespace emscripten

#define EMSCRIPTEN_BINDINGS(name) [[maybe_unused]] static void sekai_native_shim_bindings_##name()
