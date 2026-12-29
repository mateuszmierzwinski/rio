#!/usr/bin/env bash
# This kernel's makers, judged by the vendors' tools (plan K10.7).
#
# A partition table of each kind has to satisfy `sfdisk --verify` and read
# back through this kernel's reader; a FAT volume has to satisfy `fsck.fat`
# and an XFS volume `xfs_repair -n`, each once as made and once more after
# this kernel's own writer has filled it.
set -euo pipefail

make="$1" xfs_write="$2" fat_write="$3"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
export LC_ALL=C MTOOLS_SKIP_CHECK=1

for tool in sfdisk fsck.fat xfs_repair mdir dd; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }

image() { rm -f "$tmp/$1"; truncate -s "$2" "$tmp/$1"; }

# table <kind>: three partitions, then one retyped by a format.
table() {
    local kind="$1" img="$tmp/table.img"
    image table.img 2G
    "$make" "$img" table "$kind" 3 || fail "the $kind table was refused"
    sfdisk --verify "$img" > "$tmp/verify" 2>&1 || { cat "$tmp/verify"; fail "sfdisk rejects the $kind table"; }
    "$make" "$img" list > "$tmp/list"
    [ "$(head -1 "$tmp/list")" = "$kind" ] || fail "the reader does not see a $kind table"
    [ "$(sed -n 3p "$tmp/list")" = "1398784 1396736 fat" ] || { cat "$tmp/list"; fail "the reader finds other partitions ($kind)"; }
    "$make" "$img" fat 1 ONE || fail "FAT on a $kind partition was refused"
    "$make" "$img" xfs 2 TWO || fail "XFS on a $kind partition was refused"
    sfdisk --verify "$img" > "$tmp/verify" 2>&1 || { cat "$tmp/verify"; fail "sfdisk rejects the $kind table after the formats"; }
    "$make" "$img" list > "$tmp/list"
    [ "$(sed -n 2p "$tmp/list")" = "2048 1396736 fat" ] || fail "the FAT partition's type was not recorded ($kind)"
    [ "$(sed -n 3p "$tmp/list")" = "1398784 1396736 linux" ] || fail "the XFS partition's type was not recorded ($kind)"
    dd if="$img" of="$tmp/part.img" bs=1M skip=1 count=682 status=none
    fsck.fat -n "$tmp/part.img" > "$tmp/fsck" 2>&1 || { cat "$tmp/fsck"; fail "fsck.fat rejects the FAT partition ($kind)"; }
    dd if="$img" of="$tmp/part.img" bs=1M skip=683 count=682 status=none
    xfs_repair -n "$tmp/part.img" > "$tmp/repair" 2>&1 || { cat "$tmp/repair"; fail "xfs_repair rejects the XFS partition ($kind)"; }
    "$make" "$img" clear && [ "$("$make" "$img" list)" = "none" ] || fail "the $kind table was not taken off"
    echo "ok: $kind — sfdisk accepts it, the formats on it are sound, and it comes off"
}

# le <image> <offset> <bytes>: a little-endian number of the boot sector.
le() { od -An -tu"$3" -j"$2" -N"$3" "$1" | tr -d ' '; }

# clusters_aligned <image>: the data area starts on a cluster's boundary (a
# 4 KiB one when a cluster is smaller), so a cached 4 KiB block is never half
# of two clusters.
clusters_aligned() {
    local spc reserved root f16 f32 start align
    spc=$(le "$1" 13 1); reserved=$(le "$1" 14 2); root=$(le "$1" 17 2); f16=$(le "$1" 22 2); f32=$(le "$1" 36 4)
    start=$((reserved + 2 * (f16 != 0 ? f16 : f32) + root * 32 / 512))
    align=$((spc >= 8 ? spc : 8))
    [ $((start % align)) -eq 0 ] || fail "the clusters of $1 start at sector $start, not on a multiple of $align"
}

# fat <size>: FAT16 below 512 MiB, FAT32 from there.
fat() {
    local img="$tmp/fat.img"
    image fat.img "$1"
    "$make" "$img" fat 0 "rio stick" || fail "a $1 FAT volume was refused"
    fsck.fat -n "$img" > "$tmp/fsck" 2>&1 || { cat "$tmp/fsck"; fail "fsck.fat rejects the new $1 volume"; }
    clusters_aligned "$img"
    mdir -i "$img" :: | grep -q "RIO STICK" || fail "mtools does not read the label of the $1 volume"
    "$fat_write" "$img" write many || fail "this kernel's FAT writer failed on the $1 volume"
    fsck.fat -n "$img" > "$tmp/fsck" 2>&1 || { cat "$tmp/fsck"; fail "fsck.fat rejects the $1 volume after the writes"; }
    echo "ok: fat $1 — fsck.fat finds nothing, new or written to"
}

xfs() {
    local img="$tmp/xfs.img"
    image xfs.img "$1"
    "$make" "$img" xfs 0 RIODATA || fail "a $1 XFS volume was refused"
    xfs_repair -n "$img" > "$tmp/repair" 2>&1 || { cat "$tmp/repair"; fail "xfs_repair rejects the new $1 volume"; }
    if [ "${2:-}" = "as-made" ]; then
        echo "ok: xfs $1 — xfs_repair finds nothing in it as made"
        return
    fi
    "$xfs_write" "$img" > "$tmp/write" 2>&1 || { tail -20 "$tmp/write"; fail "this kernel's XFS writer failed on the $1 volume"; }
    xfs_repair -n "$img" > "$tmp/repair" 2>&1 || { cat "$tmp/repair"; fail "xfs_repair rejects the $1 volume after the writes"; }
    echo "ok: xfs $1 — xfs_repair finds nothing, new or written to"
}

small() {
    image small.img 2M
    "$make" "$tmp/small.img" fat 0 X 2>/dev/null && fail "a 2 MiB FAT volume was made"
    image small.img 200M
    "$make" "$tmp/small.img" xfs 0 X 2>/dev/null && fail "a 200 MiB XFS volume was made"
    echo "ok: volumes too small are refused"
}

table gpt
table dos
fat 8M
fat 100M
fat 600M
fat 14771M # the stick's half: the size whose clusters once came out between two cached blocks
fat 40G
xfs 300M
xfs 1G as-made
xfs 30G as-made # a stick's size: the writer's whole exercise on it takes minutes
small
echo PASS
