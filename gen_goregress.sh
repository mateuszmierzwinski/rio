#!/usr/bin/env bash
# gen_goregress.sh [goregress flags...] — the Go regression gate (plan B6.6).
#
# Builds tools/goregress, power-cycles the board through the bridge, waits for
# it, and runs every check of docs/gpu/go-regression.md. The JSON result is kept
# in .cache/goregress/<UTC timestamp>.json (gitignored); copy one into
# docs/gpu/evidence/ when it is a plan row's evidence.
#
# Required before every commit that changes what runs on the board: anything
# under kernel/ or userland/ that has been deployed to it (CLAUDE.md, "Go
# regression gate"). Exit status is goregress's: 0 pass, 1 a check failed,
# 2 the board did not answer.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"
. tools/hil/wrap.sh # away from home the gate goes over the VPN
bazel build //tools/goregress/cmd/goregress > /dev/null 2>&1 || { echo "gen_goregress: build failed" >&2; exit 2; }
BIN="$ROOT/$(bazel cquery --output=files //tools/goregress/cmd/goregress 2> /dev/null | head -1)"
mkdir -p .cache/goregress
OUT=".cache/goregress/$(date -u +%Y%m%dT%H%M%SZ).json"
tools/hil/hang_dump.sh # a hung board is asked why, before its power is cut
set +e
# RIO_HIL_WRAP: away from home, tools/hil/at_home.py carries the gate there.
${RIO_HIL_WRAP:-} "$BIN" -boot -json "$OUT" "$@"
rc=$?
set -e
# 2: the board never answered. The next thing it gets is a power cycle.
[ "$rc" -ne 2 ] || tools/hil/hang_dump.sh
echo "gen_goregress: result in $OUT (exit $rc)"
exit "$rc"
