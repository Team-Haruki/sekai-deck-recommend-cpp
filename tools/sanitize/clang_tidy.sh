#!/usr/bin/env bash
# Curated clang-tidy run (.clang-tidy) over the engine sources, deduplicated and
# counted per check, compared against tools/sanitize/clang_tidy_baseline.txt.
#   tools/sanitize/clang_tidy.sh <build-dir> [--update-baseline]
# <build-dir> must have compile_commands.json (-DCMAKE_EXPORT_COMPILE_COMMANDS=ON).
# CLANG_TIDY selects the binary (default clang-tidy), JOBS the parallelism.
# Exit 1 when any check has more warnings than its baseline (CI treats the job as
# non-blocking; it reports the delta in the step summary).
set -euo pipefail
cd "$(dirname "$0")/../.."
build="$1"; mode="${2:-}"
tidy="${CLANG_TIDY:-clang-tidy}"
baseline=tools/sanitize/clang_tidy_baseline.txt
log="$build/clang-tidy.log"
# The wasm binding needs emsdk headers; everything else is in compile_commands.json.
find src -name '*.cpp' ! -name sekai_deck_recommend_wasm.cpp | sort \
  | xargs -P "${JOBS:-4}" -n 2 "$tidy" -p "$build" --quiet > "$log" 2>/dev/null || true
# Headers are reported once per including TU: dedupe on repo-relative location.
root="$PWD/"
# (3rdparty headers live under */src/ too, so the HeaderFilterRegex cannot exclude them.)
grep -E ': warning: .*\[[A-Za-z0-9.,-]+\]$' "$log" | sed "s|^$root||" | grep -v '^3rdparty/' \
  | sort -u > "$build/clang-tidy.warnings" || true
sed -E 's/.*\[([^],]+)(,[^]]*)?\]$/\1/' "$build/clang-tidy.warnings" | sort | uniq -c \
  | awk '{print $2, $1}' | sort > "$build/clang-tidy.counts"
total=$(wc -l < "$build/clang-tidy.warnings" | tr -d ' ')
echo "clang-tidy: $total unique warnings"
cat "$build/clang-tidy.counts"
if [ "$mode" = "--update-baseline" ]; then
  { echo "# check count  (tools/sanitize/clang_tidy.sh <build> --update-baseline; Linux/libstdc++ CI numbers)"
    cat "$build/clang-tidy.counts"; } > "$baseline"
  echo "baseline updated: $baseline"
  exit 0
fi
worse=0
while read -r check count; do
  base=$(awk -v c="$check" '$1 == c {print $2}' "$baseline" 2>/dev/null)
  base=${base:-0}
  if [ "$count" -gt "$base" ]; then
    echo "REGRESSION $check: $count > baseline $base"
    grep "\[$check" "$build/clang-tidy.warnings" | head -20
    worse=1
  fi
done < "$build/clang-tidy.counts"
exit $worse
