"$check" --r1 "$tmp/c.img" || fail "the R1 case failed"
image d
"$check" --repair "$tmp/d.img" || fail "the live repair case failed"
xfs_repair -n "$tmp/d.img" >"$tmp/d.repair" 2>&1 || {
    cat "$tmp/d.repair" >&2
    fail "xfs_repair -n found damage after the live repair"
}
echo "xfs_lock_test: xfs_repair -n finds nothing after the live repair"
#!/usr/bin/env bash
# The XFS volume lock (ROADMAP §3 L1) under real threads, on images mkfs.xfs
# made: `xfs_lock_check` runs the cases (two volumes sharing the core's
# scratch, with one lock, none and one per volume; a live check beside a
# reader, a writer and a late reader), then `xfs_repair -n` judges every
# image, then the R1 case damages one on purpose.
set -euo pipefail

check="$1"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"

for tool in mkfs.xfs xfs_repair; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }

# proto <prefix>: a protofile whose directory /<prefix> holds 300 empty files
# named <prefix>-NNNN-…. Our writer grows only one-block directory blocks, so
# mkfs builds the two-block ones the scratch case reads.
proto() {
    local p="$tmp/proto.$1"
    : >"$tmp/empty"
    {
        printf 'dummy\n0 0\nd--755 0 0\n%s d--755 0 0\n' "$1"
        for i in $(seq 0 299); do
            printf '%s-%04d-a-name-long-enough-to-fill ---644 0 0 %s\n' "$1" "$i" "$tmp/empty"
        done
        printf '$\n$\n'
    } >"$p"
    echo "$p"
}

# image <name> [mkfs options...]
image() {
    local img="$tmp/$1.img"
    shift
    rm -f "$img"
    truncate -s 300M "$img"
    mkfs.xfs -q -f -n parent=0 "$@" "$img" || fail "mkfs.xfs refused $img"
}

image a -n size=8192 -p "$(proto d)"
image b -n size=8192 -p "$(proto e)"
image c
"$check" "$tmp/a.img" "$tmp/b.img" "$tmp/c.img" || fail "a case failed"
for i in a b c; do
    xfs_repair -n "$tmp/$i.img" >"$tmp/$i.repair" 2>&1 || {
        cat "$tmp/$i.repair" >&2
        fail "xfs_repair -n found damage on image $i"
    }
done
echo "xfs_lock_test: xfs_repair -n finds nothing on the three images"
"$check" --r1 "$tmp/c.img" || fail "the R1 case failed"
image d
"$check" --repair "$tmp/d.img" || fail "the live repair case failed"
xfs_repair -n "$tmp/d.img" >"$tmp/d.repair" 2>&1 || {
    cat "$tmp/d.repair" >&2
    fail "xfs_repair -n found damage after the live repair"
}
echo "xfs_lock_test: xfs_repair -n finds nothing after the live repair"
echo "xfs_lock_test: PASS"
