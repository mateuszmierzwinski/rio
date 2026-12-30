#!/usr/bin/env bash
# Coverage for relhub, through Bazel (Rule 23.2), converted from the LCOV
# rules_go emits into the Go coverprofile SonarQube-compatible analysers read
# (Binnacle included).
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
cd "$ROOT"
bazel coverage --combined_report=lcov //tools/relhub/... 2>&1 | tail -3
DAT="bazel-out/_coverage/_coverage_report.dat"
test -f "$DAT" || { echo "no combined report at $DAT" >&2; exit 1; }
# LCOV SF:/DA: -> Go coverprofile with the module's import path, one

awk '
  /^SF:/ { file = substr($0, 4); sub(/^tools\/relhub\//, "mattmierzwinski.com/rio/tools/relhub/", file); next }
  /^DA:/ {
    split(substr($0, 4), a, ",")
    printf "%s:%d.1,%d.1 1 %d\n", file, a[1], a[1], (a[2] > 0 ? 1 : 0)
  }
' "$DAT" > tools/relhub/coverage.tmp
{ echo "mode: set"; cat tools/relhub/coverage.tmp; } > tools/relhub/coverage.out
rm -f tools/relhub/coverage.tmp
echo "coverage.out: $(wc -l < tools/relhub/coverage.out) lines"
