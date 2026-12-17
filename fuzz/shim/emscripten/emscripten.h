// Native stand-in for <emscripten/emscripten.h>. EM_JS bodies are JavaScript and
// are dropped; the native harnesses never call the JS error bridge.
#pragma once

#define EM_JS(ret, name, params, ...) [[maybe_unused]] static ret name params {}
