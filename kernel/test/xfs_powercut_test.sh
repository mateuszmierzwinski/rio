#!/usr/bin/env bash
# A power cut after any device write leaves a filesystem (plan K6.4).
#
# `xfs_powercut <image> load <n>` runs a fixed sequence of operations with a
# checkpoint every n of them, and with XFS_POWERCUT_AFTER=<blocks> ends on the
# spot once the device has taken that many blocks. For every such place, on
# several kinds of mkfs.xfs image and three checkpoint patterns:
#   - `xfs_powercut <image> check` mounts what is left (the mount replays the
#     log) and must find the tree as it was after a whole number of the
#     operations;
#   - `xfs_repair -n` must then find nothing.
# A few thousand cut points; minutes, so it is in the deep tier.
# The sequence leaves nothing behind, so it can also run many times over.
set -euo pipefail

powercut="$1"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"

for tool in mkfs.xfs xfs_repair; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }

# cut_everywhere <label> <checkpoint every> [mkfs options...]
#
# ROUNDS (1) is how many times the sequence runs, STRIDE (1) which cut points
# are tried: every one, or every so-manyth of a long run.
cut_everywhere() {
    local label="$1" every="$2" rounds="${ROUNDS:-1}" stride="${STRIDE:-1}" tried=0
    shift 2
    local base="$tmp/base.img" img="$tmp/cut.img" total n
    rm -f "$base"
    truncate -s 300M "$base"
    mkfs.xfs -q -f -n parent=0 "$@" "$base" || fail "mkfs.xfs refused the $label image"
    cp --sparse=always "$base" "$img"
    total="$("$powercut" "$img" load "$every" "$rounds" 2>/dev/null | sed -n 's/^blocks written: //p')"
    [ -n "$total" ] && [ "$total" -gt 0 ] || fail "the sequence did not run to its end on $label"
    for n in $(seq 1 "$stride" "$total"); do
        tried=$((tried + 1))
        cp --sparse=always "$base" "$img"
        XFS_POWERCUT_AFTER="$n" "$powercut" "$img" load "$every" "$rounds" >/dev/null 2>&1 ||
            fail "$label, checkpoint every $every: the load failed before the cut at $n"
        "$powercut" "$img" check > "$tmp/check.out" 2>&1 || {
            tail -5 "$tmp/check.out"
            fail "$label, checkpoint every $every, cut after block $n: not a whole number of operations"
        }
        xfs_repair -n "$img" > "$tmp/repair.out" 2>&1 || {
            cat "$tmp/repair.out"
            fail "$label, checkpoint every $every, cut after block $n: xfs_repair finds damage"
        }
    done
    echo "ok: $label, a checkpoint every $every — $tried of $total cut points, each a whole number of operations and clean"
}

for every in 0 1 4; do
    cut_everywhere defaults "$every"
done
cut_everywhere minimal 3 -m crc=1,finobt=1,reflink=0,rmapbt=0,bigtime=0,inobtcount=0 -i sparse=0,nrext64=0
cut_everywhere inodes1k 3 -i size=1024
cut_everywhere sector4k 3 -s size=4096
# The sequence 120 times over writes 26,000 blocks through a log of 16,384:
# the log wraps, and a cut finds records of the lap before past its head.
ROUNDS=120 STRIDE=41 cut_everywhere wrapped 0
echo "PASS"
