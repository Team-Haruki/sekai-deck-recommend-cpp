#!/usr/bin/env bash
# Run a Python command against a sanitizer-instrumented build of the native module.
#   tools/sanitize/run_python.sh <build-dir> <python> <args...>
# Picks the sanitizer runtime from the compiler recorded in <build-dir>/CMakeCache.txt
# and preloads it (DYLD_INSERT_LIBRARIES on macOS, LD_PRELOAD on Linux): an
# uninstrumented python cannot load an ASan/TSan extension otherwise ("interceptors
# not installed" / "runtime does not come first"). Without the preload TSan silently
# proves nothing, so the script refuses to run if it cannot find the runtime.
set -euo pipefail
build="$1"; shift
cache="$build/CMakeCache.txt"
cxx=$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' "$cache")
san=$(sed -n 's/^SEKAI_SANITIZE:[A-Z]*=//p' "$cache")
[ -n "$san" ] || { echo "run_python.sh: $build is not a SEKAI_SANITIZE build" >&2; exit 2; }
case "$(uname -s)" in
  Darwin) case "$san" in *thread*) lib=libclang_rt.tsan_osx_dynamic.dylib ;; *) lib=libclang_rt.asan_osx_dynamic.dylib ;; esac ;;
  *) arch=$(uname -m)
     case "$san" in *thread*) lib=libclang_rt.tsan-$arch.so ;; *) lib=libclang_rt.asan-$arch.so ;; esac
     if "$cxx" --version | grep -qi gcc; then
       case "$san" in *thread*) lib=libtsan.so ;; *) lib=libasan.so ;; esac
     fi ;;
esac
rt=$("$cxx" -print-file-name="$lib")
if [ ! -f "$rt" ]; then
  # per-target runtime dirs (newer LLVM) drop the arch suffix: libclang_rt.asan.so
  alt=$(echo "$lib" | sed 's/-[a-z0-9_]*\.so$/.so/')
  rt=$("$cxx" -print-file-name="$alt")
fi
[ -f "$rt" ] || { echo "run_python.sh: sanitizer runtime $lib not found via $cxx" >&2; exit 2; }
export SEKAI_BINDING_DIR="$build" SEKAI_BENCH_SO_DIR="$build" DECK_RL_SEED_CACHE_DISABLE=1
# Python itself is not instrumented: its allocations look like leaks to LSan.
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0:abort_on_error=1:halt_on_error=1}"
repo="$(cd "$(dirname "$0")/../.." && pwd)"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1:suppressions=$repo/tools/sanitize/ubsan.supp}"
export TSAN_OPTIONS="${TSAN_OPTIONS:-halt_on_error=1:second_deadlock_stack=1}"
if [ "$(uname -s)" = Darwin ]; then
  export DYLD_INSERT_LIBRARIES="$rt"
else
  export LD_PRELOAD="$rt"
fi
exec "$@"
