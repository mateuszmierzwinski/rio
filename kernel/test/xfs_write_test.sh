#!/usr/bin/env bash
# The XFS writer, judged by the vendor's checker on filesystems mkfs.xfs made.
#
# `xfs_writecheck` mounts an image, does one of everything the writer does and
# flushes; `xfs_repair -n` then has to find nothing. Two images: the minimal
# feature set this writer started with, and **mkfs.xfs's defaults** (less parent
# pointers, which it refuses to write: check_refuses_parent) — reflink
# and the reverse-map tree on — which is what any drive formatted without
# special options carries, and so what the writer has to keep consistent.
set -euo pipefail

writecheck="$1"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"

for tool in mkfs.xfs xfs_repair; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }

# check <label> [mkfs options...]
check() {
    local label="$1"
    shift
    local img="$tmp/$label.img"
    rm -f "$img"
    truncate -s "${IMG_SIZE:-300M}" "$img"
    mkfs.xfs -q -f -n parent=0 "$@" "$img" || fail "mkfs.xfs refused the $label image"
    # shellcheck disable=SC2086 # STEPS is a word list on purpose
    "$writecheck" "$img" ${STEPS:-} || fail "the writes did not all succeed on the $label image"
    if ! xfs_repair -n "$img" > "$tmp/$label.repair" 2>&1; then
        cat "$tmp/$label.repair"
        fail "xfs_repair finds the $label image damaged after the writes"
    fi
    rm -f "$img"
    echo "ok: $label — xfs_repair finds nothing after the writes"
}

# check_rt <label> <rt extent size>: the same, with a realtime device beside
# it — the bitmap, the summary and sb_frextents are judged with -r.
check_rt() {
    local label="$1" extsize="$2"
    local img="$tmp/$label.img" rt="$tmp/$label.rt"
    rm -f "$img" "$rt"
    truncate -s 300M "$img"
    truncate -s 64M "$rt"
    mkfs.xfs -q -f -n parent=0 -r rtdev="$rt",extsize="$extsize" "$img" || fail "mkfs.xfs refused the $label image"
    XFS_WRITECHECK_RT="$rt" "$writecheck" "$img" realtime || fail "the realtime writes did not all succeed on $label"
    if ! xfs_repair -n -r "$rt" "$img" > "$tmp/$label.repair" 2>&1; then
        cat "$tmp/$label.repair"
        fail "xfs_repair finds the $label image damaged after the realtime writes"
    fi
    rm -f "$img" "$rt"
    echo "ok: $label — xfs_repair finds nothing after the realtime writes"
}

# **Parent pointers (xfsprogs 7.1 makes them by default) are refused for
# writing.** This writer does not keep them, so every image above is made with
# -n parent=0, and an image with them must mount read-only: the writes fail and
# xfs_repair still finds the image whole.
check_refuses_parent() {
    local img="$tmp/parent.img"
    rm -f "$img"
    truncate -s 300M "$img"
    mkfs.xfs -q -f -n parent=1 "$img" || fail "mkfs.xfs refused the parent image"
    if "$writecheck" "$img" > "$tmp/parent.out" 2>&1; then
        fail "the writer wrote to a filesystem with parent pointers"
    fi
    grep -q "parent pointers are not maintained here" "$tmp/parent.out" || fail "no refusal line for parent pointers"
    xfs_repair -n "$img" > "$tmp/parent.repair" 2>&1 || { cat "$tmp/parent.repair"; fail "the refused image was damaged"; }
    rm -f "$img"
    echo "ok: parent — a filesystem with parent pointers is refused for writing and left whole"
}

# **The control for the log.** A transaction leaves the log dirty until a
# flush writes the unmount record after the in-place blocks; every run above
# and below ends with that flush. Here the unmount record is held back, and
# xfs_repair -n must object — or its silence elsewhere says nothing about
# whether the log was left clean.
check_dirty_log_is_seen() {
    local img="$tmp/dirtylog.img"
    rm -f "$img"
    truncate -s 300M "$img"
    mkfs.xfs -q -f -n parent=0 "$img" || fail "mkfs.xfs refused the dirtylog image"
    XFS_WRITECHECK_LEAVEDIRTY=1 "$writecheck" "$img" files leavedirty || fail "the writes failed on the dirtylog image"
    if LC_ALL=C xfs_repair -n "$img" > "$tmp/dirtylog.repair" 2>&1; then
        fail "xfs_repair -n accepted a log left dirty: its verdicts would not show one"
    fi
    grep -q "metadata changes in a log" "$tmp/dirtylog.repair" || { cat "$tmp/dirtylog.repair"; fail "xfs_repair objected, but not to the log"; }
    rm -f "$img"
    echo "ok: dirtylog — xfs_repair -n objects to a log left dirty"
}

check_refuses_parent
check_dirty_log_is_seen
# A commit, then a power cut before the flush: replayed, then judged clean.
STEPS=commitcrash check commitcrash
check_rt realtime4k 4k
check_rt realtime16k 16k

# A directory of 200,000 long names, on an image of its own: its hash index
# grows a level of nodes and its free index a second block, then every name
# is removed (the `bigdir` step).
XFS_WRITECHECK_BIGDIR=1 STEPS=bigdir IMG_SIZE=1G check bigdir

check minimal -m crc=1,finobt=1,reflink=0,rmapbt=0,bigtime=0,inobtcount=0 -i sparse=0,nrext64=0
check defaults
# The board's root in miniature: made as it was (`-n parent=0 -i exchange=0`,
# reverse map, reflink, sparse inodes), eight groups. The repair steps damage
# inodes the way its power cut did — `/var/lib/binnacle` above all — and this
# kernel repairs them — the directory and its database both bad, the database
# recovered from the reverse map (`repairdbdir`), a sparse shared file
# (`repairsparse`), a damaged group rebuilt (R5: its AGF `repairagf`, its AGI
# `repairagi`, headers + a tree root + the directory and database
# `repairagboth`, and all that with its reverse map gone `repairagrmap`), and
# every boot policy (`bootrepair`); every image above runs
# them too (`minimal`, with no reverse map, must see the repair refuse).
IMG_SIZE=1G STEPS="repairclean repairflag repairbadinode repairbaddir repairbadsfdir repairtwo repairdbdir repairsparse repairagf repairagi repairagboth repairagrmap bootrepair" \
    check board -d agcount=8 -i exchange=0
# The same damage repaired LIVE (ROADMAP §3 L3): every repair through
# `xfs_repair_live` with the volume held shared and each changed object locked;
# the steps' own expectations and xfs_repair -n judge it as they judge the boot's.
XFS_WRITECHECK_LIVE=1 IMG_SIZE=1G STEPS="repairclean repairflag repairbadinode repairbaddir repairbadsfdir repairtwo repairdbdir repairsparse repairagf repairagi repairagboth repairagrmap bootrepair" \
    check boardlive -d agcount=8 -i exchange=0
check sector4k -s size=4096

# Files `mkfs` put there itself, through a proto file: chunks filled the way
# Linux fills them, so the full ones are missing from the free-inode tree,
# and the steps read every file back before removing them all. The payload
# is the board fixtures' — bytes `i % 256` — made without any interpreter.
LC_ALL=C awk 'BEGIN { for (i = 0; i < 65536; i++) printf "%c", i % 256 }' > "$tmp/payload"
{
    printf 'dummy\n0 0\nd--755 0 0\n'
    for i in $(seq 1 200); do echo "p$i ---644 0 0 $tmp/payload"; done
    echo '$'
} > "$tmp/proto"
check fromproto -p "$tmp/proto"
# 1024-byte inodes: a shortform directory whose fork is past the 412 bytes
# this reader caches is refused per inode, and the rest still works.
{
    printf 'dummy\n0 0\nd--755 0 0\n'
    echo 'big d--755 0 0'
    for i in $(seq -w 1 25); do echo "name-of-entry-$i ---644 0 0 /dev/null"; done
    echo '$'
    echo 'beside d--755 0 0'
    echo 's1 ---644 0 0 /dev/null'
    echo '$'
    echo '$'
} > "$tmp/bigproto"
# Inodes over 512 bytes: forks past the inode's 412-byte cache are read
# from the inode's block, so every step runs on them too; /big is a
# shortform directory whose 848-byte fork needs exactly that.
check bigfork -i size=1024 -p "$tmp/bigproto"
check inodes1k -i size=1024
check inodes2k -i size=2048
echo PASS
