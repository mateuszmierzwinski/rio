#!/usr/bin/env bash
# A keyboard that comes and goes (plan K10.1) end to end in QEMU: a qemu-xhci
# with nothing on it at boot, tests/userland/hidplug's hidplug_test as /init,
# and this script plugging, typing and pulling through the emulator's monitor
# when the program asks.
#
#   hidplug_qemu_test.sh <image> <hidplug_test> [prog_qemu_test.sh]
#
# What it proves: /dev/hid and the usbhid thread with no keyboard at boot; a
# keyboard plugged into a root port enumerated, configured, put in the boot
# protocol and its reports delivered though the poll was already running; a
# key held when it is pulled let go; and the pipe's entry used again by the
# next keyboard. HID_THROUGH_HUB=1 plugs them into a hub's port, as the
# board's keyboards are (QEMU's hub is full speed: no transaction translator).
set -euo pipefail

image="$1"
program="$2"
here="$(cd "$(dirname "$0")" && pwd)"
prog_test="${3:-$here/prog_qemu_test.sh}"

monitor() {
    exec 3<>"/dev/tcp/127.0.0.1/$1"
    printf '%s\n' "$2" >&3
    sleep "${3:-0.5}"
    exec 3>&-
}

# Waits for the program to print its request.
asked() {
    for _ in $(seq 1 600); do
        grep -q "hidplug: $2" "$1" 2>/dev/null && return 0
        sleep 0.2
    done
    return 1
}

if [ "${HIDPLUG_DRIVE:-}" = 1 ]; then
    port="$image" log="$program"
    where="${HIDPLUG_PORT:+,port=$HIDPLUG_PORT}"
    asked "$log" "plug a keyboard" && monitor "$port" "device_add usb-kbd,bus=usbx.0,id=kbd1$where"
    asked "$log" "type a" && monitor "$port" "sendkey a"
    if asked "$log" "hold b and pull"; then
        monitor "$port" "sendkey b 4000" 1.5 # held four seconds: pulled out while it is down
        monitor "$port" "device_del kbd1"
    fi
    asked "$log" "plug another" && monitor "$port" "device_add usb-kbd,bus=usbx.0,id=kbd2$where"
    asked "$log" "type c" && { sleep 1; monitor "$port" "sendkey c"; }
    exit 0
fi

driver="$(mktemp)"
trap 'rm -f "$driver"' EXIT
devices=""
port=""
if [ "${HID_THROUGH_HUB:-}" = 1 ]; then # the keyboards go into a hub's port, as on the board
    devices=" -device usb-hub,bus=usbx.0,port=1"
    port="1.2"
elif [ "${HID_THROUGH_HUB:-}" = 2 ]; then # into a hub that is itself in a hub's port
    devices=" -device usb-hub,bus=usbx.0,port=1 -device usb-hub,bus=usbx.0,port=1.3"
    port="1.3.2"
fi
printf '#!/usr/bin/env bash\nHIDPLUG_DRIVE=1 HIDPLUG_PORT=%q exec bash %q "$@"\n' "$port" "$here/$(basename "$0")" > "$driver"
chmod +x "$driver"
QEMU_DRIVER="$driver" \
QEMU_EXTRA="-device qemu-xhci,id=usbx$devices" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 180
