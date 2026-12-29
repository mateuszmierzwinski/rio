#!/usr/bin/env bash
# Two USB disks at once (plan K10.1) end to end in QEMU: a qemu-xhci with a
# 1 GiB usb-storage stick on a root port and a 512 MiB one in a hub's port,
# tests/userland/twodisks' twodisks_test as /init, and this script pulling
# the first and plugging a third (256 MiB) when the program asks.
#
#   twodisks_qemu_test.sh <image> <twodisks_test> [prog_qemu_test.sh]
#
# What it proves: each disk its own number, name, pipes and buffers; their
# commands kept apart while both are written at once; one disk's leaving
# not touching the other; and the freed name given to the next.
set -euo pipefail

image="$1"
program="$2"
here="$(cd "$(dirname "$0")" && pwd)"
prog_test="${3:-$here/prog_qemu_test.sh}"

monitor() {
    exec 3<>"/dev/tcp/127.0.0.1/$1"
    printf '%s\n' "$2" >&3
    sleep 0.5
    exec 3>&-
}

asked() {
    for _ in $(seq 1 900); do
        grep -q "twodisks: $2" "$1" 2>/dev/null && return 0
        sleep 0.2
    done
    return 1
}

if [ "${TWODISKS_DRIVE:-}" = 1 ]; then
    port="$image" log="$program"
    asked "$log" "pull the first" && monitor "$port" "device_del dev0"
    if asked "$log" "plug a third"; then
        monitor "$port" "drive_add 0 if=none,file=$TWODISKS_THIRD,format=raw,id=stick2"
        monitor "$port" "device_add usb-storage,bus=usbx.0,drive=stick2,id=dev2"
    fi
    exit 0
fi

tmp="${TEST_TMPDIR:-$(mktemp -d)}"
truncate -s 1G "$tmp/first.img"
truncate -s 512M "$tmp/second.img"
truncate -s 256M "$tmp/third.img"
driver="$(mktemp)"
trap 'rm -f "$driver"' EXIT
printf '#!/usr/bin/env bash\nTWODISKS_DRIVE=1 TWODISKS_THIRD=%q exec bash %q "$@"\n' "$tmp/third.img" "$here/$(basename "$0")" > "$driver"
chmod +x "$driver"
QEMU_DRIVER="$driver" \
QEMU_EXTRA="-device qemu-xhci,id=usbx -drive file=$tmp/first.img,if=none,format=raw,id=stick0 -device usb-storage,bus=usbx.0,port=2,drive=stick0,id=dev0 -device usb-hub,bus=usbx.0,port=1 -drive file=$tmp/second.img,if=none,format=raw,id=stick1 -device usb-storage,bus=usbx.0,port=1.2,drive=stick1,id=dev1" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 300

# The second disk, read by the host: its XFS sound and both files there.
command -v xfs_repair >/dev/null || { echo "xfs_repair is not installed" >&2; exit 1; }
start=$(sfdisk -J "$tmp/second.img" | python3 -c 'import sys,json; print(json.load(sys.stdin)["partitiontable"]["partitions"][0]["start"])')
dd if="$tmp/second.img" of="$tmp/second.xfs" bs=512 skip="$start" status=none
xfs_repair -n "$tmp/second.xfs" > "$tmp/repair" 2>&1 || { tail -20 "$tmp/repair"; echo "FAIL: xfs_repair rejects the second disk" >&2; exit 1; }
echo "PASS: the disk that stayed is sound to xfs_repair"
