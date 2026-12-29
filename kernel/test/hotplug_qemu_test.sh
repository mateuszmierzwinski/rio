#!/usr/bin/env bash
# USB storage that comes and goes (plan K10.1) end to end in QEMU: a
# qemu-xhci with a 1 GiB usb-storage stick, tests/userland/hotplug's
# hotplug_test as /init, and this script pulling and plugging sticks through
# the emulator's monitor when the program asks.
#
#   hotplug_qemu_test.sh <image> <hotplug_test> [prog_qemu_test.sh]
#
# What it proves: a device gone from a root port dropped and its disk taken
# off the list; one that comes enumerated, brought up and listed; a disk
# pulled with a file open kept until the file closes, its writes failing;
# and its place taken by the next. Not hubs: QEMU's sticks are on root ports.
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

# Waits for the program to print its request, then does it.
when_asked() {
    local port="$1" log="$2" request="$3"
    shift 3
    for _ in $(seq 1 600); do
        grep -q "hotplug: $request" "$log" 2>/dev/null && break
        sleep 0.2
    done
    for command in "$@"; do
        monitor "$port" "$command"
    done
}

if [ "${HOTPLUG_DRIVE:-}" = 1 ]; then
    port="$image" log="$program"
    when_asked "$port" "$log" "pull the first" "device_del dev0"
    when_asked "$port" "$log" "plug the second" \
        "drive_add 0 if=none,file=$HOTPLUG_SECOND,format=raw,id=stick1" \
        "device_add usb-storage,bus=usbx.0,drive=stick1,id=dev1"
    when_asked "$port" "$log" "pull the second" "device_del dev1"
    when_asked "$port" "$log" "plug the first again" \
        "drive_add 0 if=none,file=$HOTPLUG_FIRST,format=raw,id=stick2" \
        "device_add usb-storage,bus=usbx.0,drive=stick2,id=dev2"
    exit 0
fi

tmp="${TEST_TMPDIR:-$(mktemp -d)}"
truncate -s 1G "$tmp/first.img"
truncate -s 512M "$tmp/second.img"
driver="$(mktemp)"
trap 'rm -f "$driver"' EXIT
printf '#!/usr/bin/env bash\nHOTPLUG_DRIVE=1 HOTPLUG_FIRST=%q HOTPLUG_SECOND=%q exec bash %q "$@"\n' \
    "$tmp/first.img" "$tmp/second.img" "$here/$(basename "$0")" > "$driver"
chmod +x "$driver"
QEMU_DRIVER="$driver" \
QEMU_EXTRA="-device qemu-xhci,id=usbx -drive file=$tmp/first.img,if=none,format=raw,id=stick0 -device usb-storage,bus=usbx.0,drive=stick0,id=dev0" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 240
