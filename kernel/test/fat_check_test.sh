#!/usr/bin/env bash
# This kernel's FAT check and repair (plan K10.10), judged by fsck.fat.
#
# For FAT16 and FAT32: a sound volume is found sound; then, one damage at a
# time, fsck.fat is shown to object, the check finds it without writing, the
# repair puts it right, and both fsck.fat and a second check find nothing.
set -euo pipefail

tool="$1"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
export MTOOLS_SKIP_CHECK=1 LC_ALL=C.UTF-8

for cmd in mkfs.vfat fsck.fat mcopy mmd mtype cmp; do
    command -v "$cmd" >/dev/null || { echo "$cmd is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }
found() { sed -n "s/^$1 //p" "$tmp/report"; }

head -c 100000 /dev/urandom > "$tmp/long.bin"
printf 'hello from mtools\n' > "$tmp/hello.txt"

# volume <name> <size> <mkfs options...>: a sound volume with files and a folder in it.
volume() {
    local img="$tmp/$1.base" size="$2"
    shift 2
    rm -f "$img"
    truncate -s "$size" "$img"
    mkfs.vfat -n BOOT "$@" "$img" >/dev/null
    mcopy -i "$img" "$tmp/hello.txt" ::HELLO.TXT
    mcopy -i "$img" "$tmp/long.bin" "::long name file.txt"
    mmd -i "$img" ::sub ::sub/deeper
    mcopy -i "$img" "$tmp/long.bin" ::sub/deeper/copy.bin
}

# sound <name>: nothing is found on the volume as made, and nothing is written.
sound() {
    local img="$tmp/$1.img"
    cp "$tmp/$1.base" "$img"
    "$tool" "$img" check > "$tmp/report" || fail "$1: the check finds something on a sound volume: $(cat "$tmp/report")"
    [ "$(found found)" = 0 ] || fail "$1: a sound volume's report: $(cat "$tmp/report")"
    grep -q "folders 2 files 3" "$tmp/report" || fail "$1: not every file and folder was looked at: $(head -1 "$tmp/report")"
    cmp -s "$img" "$tmp/$1.base" || fail "$1: a check with nothing to repair wrote to the volume"
}

# damaged <name> <how> <what the report must count>
damaged() {
    local img="$tmp/$1.img"
    cp "$tmp/$1.base" "$img"
    "$tool" "$img" break "$2" || fail "$1: could not break it: $2"
    fsck.fat -n "$img" > "$tmp/fsck" 2>&1 && fail "$1 $2: fsck.fat finds nothing wrong with the damage"
    cp "$img" "$tmp/before.img"
    "$tool" "$img" check > "$tmp/report" && fail "$1 $2: the check finds nothing"
    [ "$(found "$3")" != 0 ] || fail "$1 $2: the check did not count $3: $(cat "$tmp/report")"
    cmp -s "$img" "$tmp/before.img" || fail "$1 $2: a check that was not asked to repair wrote to the volume"
    "$tool" "$img" fix > "$tmp/report" || fail "$1 $2: the repair failed: $(cat "$tmp/report")"
    fsck.fat -n "$img" > "$tmp/fsck" 2>&1 || { cat "$tmp/fsck"; fail "$1 $2: fsck.fat still objects after the repair"; }
    "$tool" "$img" check > "$tmp/report" || fail "$1 $2: a second check still finds: $(cat "$tmp/report")"
    cmp -s <(mtype -i "$img" ::sub/deeper/copy.bin) "$tmp/long.bin" || fail "$1 $2: a file the damage did not touch changed"
    echo "ok: $1 $2 — found ($3), repaired, and sound to fsck.fat"
}

for kind in fat16 fat32; do
    if [ "$kind" = fat16 ]; then volume fat16 32M -F 16; else volume fat32 64M -F 32; fi
    sound "$kind"
    damaged "$kind" lost lost_clusters
    damaged "$kind" differ table_differs
    damaged "$kind" size sizes_wrong
    damaged "$kind" long sizes_wrong
    damaged "$kind" cut chains_cut
    damaged "$kind" cross crossed
done
echo "PASS"
