#!/usr/bin/env bash
# One user program, run as /init on minikern under QEMU, and judged by its
# own exit status (plan B2: the musl programs of //tests/userland).
#
#   prog_qemu_test.sh <image> <program> [seconds] [<path in the root>=<file>]...
#
# The program checks itself and exits 0 only when everything was right, so
# this asks four things: it exited 0, the kernel did not panic, no syscall it
# made is missing, and it ended inside the time limit. A hang is a failure
# with its own message: a lost futex wake or a join nobody wakes looks like
# nothing at all otherwise. MINIKERN_EXTRA adds kernel options. The last form
# adds files to the root: a dynamic program's loader and libraries. A path
# ending in / is a directory, and its file a tar to unpack there.
#
# QEMU_EXTRA adds emulator arguments (devices: hid_qemu_test.sh's USB keyboard
# and mouse). QEMU_DRIVER names a script run beside the emulator as
# `<script> <monitor port> <console log>`: it drives the machine through the
# monitor while the program runs (hid_qemu_test.sh types through it).
#
# The emulator is for finding and bisecting; the board stays the gate.
set -euo pipefail

image="$1"
program="$2"
limit="${3:-120}"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
log="$tmp/console.log"

for tool in qemu-system-riscv64 mkfs.xfs; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }

mkdir "$tmp/root"
install -m 755 "$program" "$tmp/root/init"
for extra in "${@:4}"; do
    case "$extra" in
        */=*) mkdir -p "$tmp/root/${extra%%=*}" && tar -xf "${extra#*=}" -C "$tmp/root/${extra%%=*}" ;;
        *) install -D -m 755 "${extra#*=}" "$tmp/root/${extra%%=*}" ;;
    esac
done

# mkfs.xfs's prototype of a directory's contents, one entry a line.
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
dd if=/dev/zero of="$tmp/fs.img" bs=1M count=300 status=none
mkfs.xfs -q -f -m crc=1,finobt=1,reflink=0,rmapbt=0,bigtime=0,inobtcount=0 \
    -i sparse=0,size=512,nrext64=0 -n ftype=1 -b size=4096 -p "$tmp/proto" "$tmp/fs.img" ||
    fail "mkfs.xfs refused to make the image"

status=0
monitor=()
if [ -n "${QEMU_DRIVER:-}" ]; then
    port=$((40000 + RANDOM % 20000))
    monitor=(-monitor "tcp:127.0.0.1:$port,server,nowait")
    : > "$log"
    "$QEMU_DRIVER" "$port" "$log" &
fi
# shellcheck disable=SC2086  # QEMU_EXTRA is words on purpose
timeout "$limit" qemu-system-riscv64 -M virt -smp 4 -accel tcg,thread=multi -m 2G -nographic \
    -bios default -kernel "$image" \
    -drive "file=$tmp/fs.img,if=none,format=raw,id=nvm0" -device nvme,serial=mkprog,drive=nvm0 \
    ${QEMU_EXTRA:-} "${monitor[@]}" \
    -append "console=sbi minikern.halt=poweroff minikern.init=1 ${MINIKERN_EXTRA:-}" \
    > "$log" 2>&1 < /dev/null || status=$?
wait
tr -d '\r' < "$log" | sed -E 's/^\[[0-9:.]+\] [A-Z] //' > "$log.clean" && mv "$log.clean" "$log"
cat "$log"

! grep -qF PANIC "$log" || fail "the kernel panicked"
[ "$status" -ne 124 ] || fail "HANG: the program had not ended after $limit s"
[ "$status" -eq 0 ] || fail "qemu exited $status"
# 500 is the number no Linux has either: misc_test asks for it on purpose.
missing="$(grep -E '^syscall: [0-9]+ is not implemented$' "$log" | grep -v ' 500 ' | head -1 || true)"
[ -z "$missing" ] || fail "it needed a syscall this kernel does not have: $missing"
grep -qE '^init: /init exited with 0 after ' "$log" ||
    fail "it did not exit 0: $(grep -m1 '^init: /init exited' "$log")"
echo PASS
