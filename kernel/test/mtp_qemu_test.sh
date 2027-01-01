#!/usr/bin/env bash
# A device that gives files (plan K10.4), end to end in QEMU: a qemu-xhci
# with the emulator's own MTP device on a root port, and QuokkaOS's mtpcheck
# as /init, which opens it through /dev/usbbulk and fetches four files this
# script made, comparing every byte.
#
#   mtp_qemu_test.sh <image> <mtpcheck> [prog_qemu_test.sh]
#
# What it proves: a still-image device is listed in /proc/usbbulk with its
# endpoints, bulk transfers both ways through a program, and the PTP session
# against an implementation that is not ours (QEMU's hw/usb/dev-mtp.c). Not
# a phone: no lock screen, no second storage, no vendor's extensions.
set -euo pipefail

image="$1"
program="$2"
here="$(cd "$(dirname "$0")" && pwd)"
prog_test="${3:-$here/prog_qemu_test.sh}"

files="$(mktemp -d)"
trap 'rm -rf -- "$files"' EXIT
mkdir "$files/DCIM"
printf 'hello from the host\n' > "$files/hello.txt"
# byte i of a file is i*7+seed, as mtpcheck expects it
pattern() { awk -v n="$1" -v seed="$2" 'BEGIN { for (i = 0; i < n; i++) printf "%c", (i * 7 + seed) % 256 }' ; }
LC_ALL=C pattern 300000 1 > "$files/big.bin"
LC_ALL=C pattern 65536 2 > "$files/even.bin"
LC_ALL=C pattern 5000 3 > "$files/DCIM/IMG_1.JPG"

QEMU_EXTRA="-device qemu-xhci,id=usbx -device usb-mtp,bus=usbx.0,rootdir=$files,readonly=on" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 120
