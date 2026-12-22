#!/usr/bin/env bash
# USB keyboards and mice (plan E4.5) end to end in QEMU: a qemu-xhci with a
# usb-kbd and a usb-mouse on its root ports, tests/userland/hid's hid_test as
# /init, and this script typing and moving through the emulator's monitor
# once the program says it is ready.
#
#   hid_qemu_test.sh <image> <hid_test> [prog_qemu_test.sh]
#
# What it proves: enumeration of every root port, the configuration
# descriptor's walk, Configure Endpoint, SET_CONFIGURATION, the boot protocol,
# interrupt transfers kept in flight, the usbhid thread's polling, and
# /dev/hid's records. Not the board's hub (a keyboard there sits behind the
# VL805's own hub, which QEMU's root ports do not have).
set -euo pipefail

image="$1"
program="$2"
here="$(cd "$(dirname "$0")" && pwd)"
prog_test="${3:-$here/prog_qemu_test.sh}"

if [ "${HID_DRIVE:-}" = 1 ]; then
    port="$image" log="$program"
    for _ in $(seq 1 240); do
        grep -q 'hid_test: ready' "$log" 2>/dev/null && break
        sleep 0.5
    done
    for command in "sendkey a" "sendkey shift-b" "sendkey ret" "mouse_move 10 -5" \
                   "mouse_button 1" "mouse_button 0" "mouse_move 0 0 1"; do
        exec 3<>"/dev/tcp/127.0.0.1/$port"
        printf '%s\n' "$command" >&3
        sleep 0.7
        exec 3>&-
    done
    exit 0
fi

driver="$(mktemp)"
trap 'rm -f "$driver"' EXIT
printf '#!/usr/bin/env bash\nHID_DRIVE=1 exec bash %q "$@"\n' "$here/$(basename "$0")" > "$driver"
chmod +x "$driver"
QEMU_DRIVER="$driver" \
QEMU_EXTRA="-device qemu-xhci,id=usbx -device usb-kbd,bus=usbx.0 -device usb-mouse,bus=usbx.0" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 120
