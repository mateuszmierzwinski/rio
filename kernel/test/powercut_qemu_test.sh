#!/usr/bin/env bash
# A power cut under the whole kernel (plan K6.4): the page cache, the
# transactions, the block cache and the NVMe driver together.
#
#   powercut_qemu_test.sh <image> <churn program> <after program> [cuts]
#
# The churn program (tests/userland/churn) is /init and never ends. The
# emulator is killed a while into it, at a different moment each time: the
# power went. The same disk is then booted with /after as init (the names
# test: it makes, renames and removes files of its own), which must run to
# its end and exit 0 on a root the kernel mounted read-write: the mount
# replays the log. Then `xfs_repair -n` must find nothing. `cuts` times over
# (5 by default), on the disk as each round leaves it.
set -euo pipefail

image="$1"
churn="$2"
after="$3"
cuts="${4:-5}"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
log="$tmp/console.log"

for tool in qemu-system-riscv64 mkfs.xfs xfs_repair xfs_logprint; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

# A failure keeps the disk as the cut left it, as the next boot left it, and
# that boot's console, where POWERCUT_KEEP says: the cut cannot be had again.
fail() {
    if [ -n "${POWERCUT_KEEP:-}" ]; then
        mkdir -p "$POWERCUT_KEEP"
        cp --sparse=always "$tmp/fs.img" "$POWERCUT_KEEP/after.img" 2>/dev/null || true
        cp --sparse=always "$tmp/cut.img" "$POWERCUT_KEEP/cut.img" 2>/dev/null || true
        cp "$log" "$POWERCUT_KEEP/console.log" 2>/dev/null || true
    fi
    echo "FAIL: $1" >&2
    exit 1
}

mkdir -p "$tmp/root/tmp" "$tmp/root/bin"
install -m 755 "$churn" "$tmp/root/init"
install -m 755 "$after" "$tmp/root/after"
for extra in "${@:5}"; do
    install -D -m 755 "${extra#*=}" "$tmp/root/${extra%%=*}"
done
proto_of() {
    local entry
    for entry in "$1"/*; do
        [ -e "$entry" ] || continue
        if [ -d "$entry" ]; then
            echo "$(basename "$entry") d--755 0 0"
            proto_of "$entry"
            echo '$'
        else
            echo "$(basename "$entry") ---755 0 0 $entry"
        fi
    done
}
{ printf 'dummy\n0 0\nd--755 0 0\n'; proto_of "$tmp/root"; echo '$'; } > "$tmp/proto"
dd if=/dev/zero of="$tmp/fs.img" bs=1M count=600 status=none
mkfs.xfs -q -f -n parent=0 -p "$tmp/proto" "$tmp/fs.img" || fail "mkfs.xfs refused to make the image"

# boot <seconds> <extra kernel options>: the machine, for at most that long.
boot() {
    timeout -s KILL "$1" qemu-system-riscv64 -M virt -smp 4 -accel tcg,thread=multi -m 2G -nographic \
        -bios default -kernel "$image" \
        -drive "file=$tmp/fs.img,if=none,format=raw,id=nvm0,cache=writethrough" \
        -device nvme,serial=mkprog,drive=nvm0 \
        -append "console=sbi minikern.halt=poweroff minikern.init=1 $2" > "$log" 2>&1 < /dev/null || true
    tr -d '\r' < "$log" | sed -E 's/^\[[0-9:.]+\] [A-Z] //' > "$log.clean" && mv "$log.clean" "$log"
}

for round in $(seq 1 "$cuts"); do
    boot $((12 + RANDOM % 25)) ""
    ! grep -qF PANIC "$log" || { tail -20 "$log"; fail "round $round: the kernel panicked under the load"; }
    cp --sparse=always "$tmp/fs.img" "$tmp/cut.img"
    state="$(LC_ALL=C xfs_logprint -t "$tmp/cut.img" 2>/dev/null | sed -n 's/.*log tail: \([0-9]*\) head: \([0-9]*\) state: <\(.*\)>.*/log \3, tail \1 head \2/p')"
    boot 300 "minikern.initpath=/after"
    ! grep -qF PANIC "$log" || { tail -20 "$log"; fail "round $round: the kernel panicked after the cut"; }
    grep -qE '^init: /after exited with 0 after ' "$log" || {
        tail -30 "$log"
        fail "round $round: after the cut the next boot did not run its program to the end"
    }
    xfs_repair -n "$tmp/fs.img" > "$tmp/repair.out" 2>&1 || {
        cat "$tmp/repair.out"
        fail "round $round: xfs_repair finds damage after the cut and the replay"
    }
    echo "ok: cut $round (${state:-log state unread}) — the next boot ran, and xfs_repair finds nothing"
done
echo PASS
