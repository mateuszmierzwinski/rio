#!/usr/bin/env bash
# Produce coverage.out (Go coverprofile) for the SonarQube gate.
#
# rules_go emits LCOV, but SonarQube's Go analyzer parses only Go's native
# coverprofile format — feeding it raw LCOV reports 0% silently (ORG.md §4,
# §12.4). The conversion below is awk, never Python (Go-tooling constraints).
#
# Scoped to the unit tests: the CVE suite is its own gate step and would only
# add noise here (ORG.md §12.18).
set -euo pipefail

PKG="//lib/go/sealed/..."
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$PROJECT_DIR"/../../.. && pwd)"
OUT="$PROJECT_DIR/coverage.out"
MODULE_PREFIX="github.com/mmierzwinski/monorepo"

( cd "$REPO_ROOT" && bazel coverage --combined_report=lcov "$PKG" )

LCOV="$REPO_ROOT/bazel-out/_coverage/_coverage_report.dat"
if [ ! -f "$LCOV" ]; then
    echo "gen_coverage: no combined LCOV report at $LCOV" >&2
    exit 1
fi

# LCOV (SF: source file, DA: line,hits) -> Go coverprofile. One one-statement
# block per covered line, hit count clamped to 0/1.
awk -v prefix="$MODULE_PREFIX" '
    BEGIN { print "mode: set" }
    /^SF:/ { file = substr($0, 4); next }
    /^DA:/ {
        split(substr($0, 4), a, ",")
        hits = (a[2] > 0) ? 1 : 0
        printf "%s/%s:%d.1,%d.2 1 %d\n", prefix, file, a[1], a[1], hits
        next
    }
' "$LCOV" > "$OUT"

echo "gen_coverage: wrote $OUT ($(wc -l < "$OUT") lines)"
