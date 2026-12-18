#!/usr/bin/env bash
# Coverage for quokkaos (fssd, its own project, left out), through Bazel (Rule 23.2), converted from the LCOV
# rules_go emits into the Go coverprofile SonarQube's Go analyser is the only
# thing that reads (ORG.md §4).
#
# rules_go writes repo-root-relative SF: paths (userland/quokkaos/...).
# Sonar matches a coverprofile line by the file's import path, so the module
# prefix of go.mod's module line (mattmierzwinski.com/...) is put in front.
# Each covered line becomes a one-statement block, count clamped to 0/1 as
# "mode: set" requires. awk rather than python, per the Go-tooling
# constraints in the root CLAUDE.md.
#
# Usage:  ./gen_coverage.sh            # writes ./coverage.out
# Then:   sonar-scanner -Dsonar.host.url=... -Dsonar.token=$(cat <repo-root>/sonartoken.txt)
set -euo pipefail

PKG="//userland/quokkaos/..."
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")"/../.. && pwd)"
OUT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/coverage.out"
MODULE_PREFIX="mattmierzwinski.com/"

( cd "$REPO_ROOT" && bazel coverage --combined_report=lcov -- "$PKG" -//userland/quokkaos/fssd/... 2>&1 | tail -3 )

LCOV="$REPO_ROOT/bazel-out/_coverage/_coverage_report.dat"
[ -f "$LCOV" ] || { echo "no combined report at $LCOV" >&2; exit 1; }

awk -v pfx="$MODULE_PREFIX" '
  BEGIN { print "mode: set" }
  /^SF:/ {
    sf = substr($0, 4)
    if (index(sf, pfx) != 1) { sf = pfx sf }
  }
  /^DA:/ {
    split(substr($0, 4), a, ",")
    cov = (a[2] > 0) ? 1 : 0
    print sf ":" a[1] ".1," a[1] ".2 1 " cov
  }
' "$LCOV" > "$OUT"

echo "coverage.out: $(grep -c ':' "$OUT") blocks"
