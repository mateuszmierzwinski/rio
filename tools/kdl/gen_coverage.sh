#!/usr/bin/env bash
# Coverage for kdl, through Bazel (Rule 23.2), converted from the LCOV
# rules_go emits into the Go coverprofile SonarQube-compatible analysers read
# (Binnacle included). Unit tests only: the CVE suite runs a server in-process
# and adds nothing a unit test does not (ORG.md §12 16c).
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
cd "$ROOT"
bazel coverage --combined_report=lcov //tools/kdl/internal/... 2>&1 | tail -3
DAT="bazel-out/_coverage/_coverage_report.dat"
test -f "$DAT" || { echo "no combined report at $DAT" >&2; exit 1; }
# LCOV SF:/DA: -> Go coverprofile with the module's import path, one
# one-statement block per line, count clamped to 0/1. awk, not python.
awk '
  /^SF:/ { file = substr($0, 4); sub(/^tools\/kdl\//, "mattmierzwinski.com/rio/tools/kdl/", file); next }
  /^DA:/ {
    split(substr($0, 4), a, ",")
    printf "%s:%d.1,%d.1 1 %d\n", file, a[1], a[1], (a[2] > 0 ? 1 : 0)
  }
' "$DAT" > tools/kdl/coverage.tmp
{ echo "mode: set"; cat tools/kdl/coverage.tmp; } > tools/kdl/coverage.out
rm -f tools/kdl/coverage.tmp
echo "coverage.out: $(wc -l < tools/kdl/coverage.out) lines"
