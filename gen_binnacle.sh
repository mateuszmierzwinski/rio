#!/usr/bin/env bash
# gen_binnacle.sh <project path> — RIO's code-quality scan (CLAUDE.md Rule 24).
#
# Scans a project into Binnacle with binnacle-scanner. Binnacle is RIO's
# code-quality server: on this laptop it runs as the systemd user service
# `binnacle` on http://127.0.0.1:8131 (ORG.md §5). Run the project's
# gen_coverage.sh first, so the report carries coverage.out.
#
# The token is binnacletoken.txt at the repository root (gitignored): a token
# made in Binnacle under your profile, Tokens. It reaches the scanner through
# its environment, never the command line.
#
# The scanner is ~/.local/bin/binnacle-scanner (built from
# $MONOREPO/src/go/tools/binnacle, which stays in the monorepo); BINNACLE_SCANNER
# overrides it. Exit status: the scanner's (-wait fails when the quality gate
# fails); 2 when the token, scanner or sonar-project.properties is missing.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")" && pwd)"
PROJECT="${1:?usage: gen_binnacle.sh <project path, e.g. userland/quokkaos>}"
PROJECT_DIR="$REPO_ROOT/${PROJECT%/}"
URL="${BINNACLE_URL:-http://127.0.0.1:8131}"
TOKEN_FILE="$REPO_ROOT/binnacletoken.txt"
SCANNER="${BINNACLE_SCANNER:-$HOME/.local/bin/binnacle-scanner}"

if [ ! -f "$TOKEN_FILE" ]; then
    echo "gen_binnacle: no binnacletoken.txt at the repository root: make a token in Binnacle ($URL, your profile, Tokens) and save it there" >&2
    exit 2
fi
if [ ! -x "$SCANNER" ]; then
    echo "gen_binnacle: no scanner at $SCANNER: build //src/go/tools/binnacle/cmd/binnacle-scanner in \$MONOREPO and install it there" >&2
    exit 2
fi
if [ ! -f "$PROJECT_DIR/sonar-project.properties" ]; then
    echo "gen_binnacle: $PROJECT has no sonar-project.properties (Rule 24)" >&2
    exit 2
fi

BINNACLE_URL="$URL" BINNACLE_TOKEN="$(cat "$TOKEN_FILE")" \
    "$SCANNER" -quiet -no-update -wait -dir "$PROJECT_DIR"
