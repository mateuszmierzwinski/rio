#!/usr/bin/env bash
# Coverage for QMC, through Bazel (Rule 23.2), converted from the LCOV
# rules_go emits into the Go coverprofile SonarQube's analyser is the only
# thing that reads. Same shape as tools/boardfs/gen_coverage.sh.
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
cd "$ROOT"
bazel coverage --combined_report=lcov //tools/qmc/... 2>&1 | tail -3
DAT="bazel-out/_coverage/_coverage_report.dat"
test -f "$DAT" || { echo "no combined report at $DAT" >&2; exit 1; }
# LCOV SF:/DA: -> Go coverprofile. awk rather than python, per the
# Go-tooling constraints in the root CLAUDE.md.
awk '
  /^SF:/ { file = substr($0, 4); next }
  /^DA:/ {
    split(substr($0, 4), a, ",")
    printf "%s:%d.1,%d.1 1 %d\n", file, a[1], a[1], a[2]
  }
' "$DAT" > tools/qmc/coverage.out
{ echo "mode: set"; cat tools/qmc/coverage.out; } > tools/qmc/coverage.tmp
mv tools/qmc/coverage.tmp tools/qmc/coverage.out
echo "coverage.out: $(wc -l < tools/qmc/coverage.out) lines"
