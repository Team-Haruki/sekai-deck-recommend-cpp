#!/usr/bin/env bash
# Run the libFuzzer harnesses for a fixed time each.
#   tools/sanitize/run_fuzzers.sh <build-dir> <seconds> [harness...]
# Harnesses default to all five. Seeds come from fuzz/corpus/<name>; the growing
# corpus lives in <build-dir>/fuzz-corpus/<name> (never commit it) and crash /
# timeout / OOM inputs land in <build-dir>/fuzz-artifacts/<name>/. Extra libFuzzer
# flags can be passed in FUZZ_FLAGS (e.g. "-jobs=4 -workers=4").
set -euo pipefail
cd "$(dirname "$0")/../.."
build="$1"; seconds="$2"; shift 2
harnesses=("$@")
[ ${#harnesses[@]} -gt 0 ] || harnesses=(fuzz_userdata fuzz_masterdata fuzz_options fuzz_musicmetas fuzz_chart)
export DECK_RL_SEED_CACHE_DISABLE=1
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0:abort_on_error=1}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1:suppressions=$PWD/tools/sanitize/ubsan.supp}"
status=0
for h in "${harnesses[@]}"; do
  name="${h#fuzz_}"
  corpus="$build/fuzz-corpus/$name"; artifacts="$build/fuzz-artifacts/$name"
  mkdir -p "$corpus" "$artifacts"
  log="$build/fuzz-$name.log"
  echo "== $h for ${seconds}s"
  # shellcheck disable=SC2086
  if ! "$build/fuzz/$h" -max_total_time="$seconds" -timeout=20 -rss_limit_mb=2048 -max_len=16384 \
      -print_final_stats=1 -artifact_prefix="$artifacts/" ${FUZZ_FLAGS:-} \
      "$corpus" "fuzz/corpus/$name" > "$log" 2>&1; then
    status=1
    echo "!! $h found a problem; log: $log, inputs: $artifacts"
    grep -E 'ERROR: |runtime error|SUMMARY|Test unit written' "$log" | head -20 || true
  fi
  grep -E '^stat::number_of_executed_units|^stat::peak_rss_mb|cov: [0-9]+' "$log" | tail -3 || true
done
exit $status
