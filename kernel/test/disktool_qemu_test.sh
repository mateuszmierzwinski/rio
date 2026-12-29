#!/usr/bin/env bash
# Partitioning and formatting (plan K10.7) end to end in QEMU: a qemu-xhci
# with an empty 1 GiB usb-storage stick, tests/userland/disktool's
# disktool_test as /init, and then the host's tools on what the kernel left
# on the stick.
#
#   disktool_qemu_test.sh <image> <disktool_test> [prog_qemu_test.sh]
#
# What it proves: a USB disk found at boot and listed; /proc/diskctl's
# refusals (the root, a mounted volume, nonsense); a GPT and a DOS table
# written and read back; XFS and FAT made, mounted and written to; and the
# result sound to sfdisk, xfs_repair and fsck.fat, with the files' words
# where they were written.
set -euo pipefail

image="$1"
program="$2"
here="$(cd "$(dirname "$0")" && pwd)"
prog_test="${3:-$here/prog_qemu_test.sh}"
tmp="${TEST_TMPDIR:-$(mktemp -d)}"
stick="$tmp/stick.img"
export LC_ALL=C MTOOLS_SKIP_CHECK=1

for tool in sfdisk xfs_repair fsck.fat mtype; do
    command -v "$tool" >/dev/null || { echo "$tool is not installed" >&2; exit 1; }
done

fail() { echo "FAIL: $1" >&2; exit 1; }

truncate -s 1G "$stick"
QEMU_EXTRA="-device qemu-xhci,id=usbx -drive file=$stick,if=none,format=raw,id=stick0 -device usb-storage,bus=usbx.0,drive=stick0" \
MINIKERN_EXTRA="minikern.usb ${MINIKERN_EXTRA:-}" \
    bash "$prog_test" "$image" "$program" 240

sfdisk --verify "$stick" > "$tmp/verify" 2>&1 || { cat "$tmp/verify"; fail "sfdisk rejects the table the kernel wrote"; }
sfdisk -l "$stick" | grep -q "W95 FAT32 (LBA)" || fail "the FAT partition's type was not recorded"
dd if="$stick" of="$tmp/first.img" bs=1M skip=1 count=512 status=none
dd if="$stick" of="$tmp/second.img" bs=1M skip=513 count=510 status=none
xfs_repair -n "$tmp/first.img" > "$tmp/repair" 2>&1 || { cat "$tmp/repair"; fail "xfs_repair rejects the XFS the kernel made and wrote to"; }
fsck.fat -n "$tmp/second.img" > "$tmp/fsck" 2>&1 || { cat "$tmp/fsck"; fail "fsck.fat rejects the FAT the kernel made and wrote to"; }
[ "$(mtype -i "$tmp/second.img" ::hello.txt)" = "hello from RIO, on FAT" ] || fail "the file on FAT does not read back on the host"
echo "PASS: the stick is sound to sfdisk, xfs_repair and fsck.fat"
