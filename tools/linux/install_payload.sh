#!/bin/sh
# install_payload.sh — puts the oracle kernel's modules and the PowerVR firmware
# into the Linux oracle's Debian root (plan A1.3), from this machine, over SSH.
#
#   tools/linux/install_payload.sh [board]        # board defaults to 192.168.86.20
#
# The board must be running the RAM oracle (boot_linux.py without --root) with
# the LINUX partition mounted at /mnt/linux (rootfs-debian.sh mounts it). The
# script refuses unless /mnt/linux is the partition labelled LINUX, so
# minikern's ROOT cannot be written by mistake.
#
# What it copies, and from where:
#   .cache/linux-oracle/<release>/modules/lib/modules/<release>  (build_linux.sh)
#     -> /lib/modules/<release>, without the "build" link into this machine's tree;
#   firmware/powervr/rogue_36.50.54.182_v1.fw (fetch_powervr.sh, checked against
#     its pinned sha256 there) -> /lib/firmware/powervr/, with its licence.
# Then depmod runs in the root, so modprobe finds the modules at boot.
#
# The firmware is Imagination's, never committed to RIO; it is copied to the
# board's own disk only, as Linux distributions ship it.
set -eu

board=${1:-192.168.86.20}
root=$(cd "$(dirname "$0")/../.." && pwd)
release=7.3.9
mods="$root/.cache/linux-oracle/$release/modules/lib/modules/$release"
fw="$root/firmware"
known="$root/.cache/linux-oracle/known_hosts"

log() { echo "install_payload: $*"; }
fail() { log "$*"; exit 1; }

# on_board runs a command on the RAM oracle, its host key checked against the
# oracle's own known_hosts (build_initramfs.sh).
on_board() {
	ssh -o BatchMode=yes -o UserKnownHostsFile="$known" -o StrictHostKeyChecking=yes "root@$board" "$@"
}

# check_inputs refuses before anything is sent when a payload is missing.
check_inputs() {
	[ -f "$mods/modules.dep" ] || fail "no modules at $mods: run tools/linux/build_linux.sh"
	[ -f "$fw/powervr/rogue_36.50.54.182_v1.fw" ] || fail "no firmware: run tools/firmware/fetch_powervr.sh"
	tools_firmware="$root/tools/firmware/fetch_powervr.sh"
	"$tools_firmware" >/dev/null || fail "firmware does not match its pinned sha256"
}

# check_target refuses unless /mnt/linux on the board is the LINUX partition.
check_target() {
	label=$(on_board 'findmnt -no LABEL /mnt/linux' || true)
	[ "$label" = LINUX ] || fail "/mnt/linux on $board is not the LINUX partition (label '$label')"
	on_board 'test -x /mnt/linux/usr/sbin/depmod' || fail "no Debian root with kmod on /mnt/linux yet"
}

# send_modules copies the module tree, leaving out the build link.
send_modules() {
	tar -C "$(dirname "$mods")" --exclude="$release/build" --exclude="$release/source" -cf - "$release" |
		on_board "rm -rf /mnt/linux/lib/modules/$release && mkdir -p /mnt/linux/lib/modules && tar -C /mnt/linux/lib/modules -xf -"
}

# send_firmware copies the firmware with its licence and provenance.
send_firmware() {
	tar -C "$fw" -cf - powervr LICENSE.powervr WHENCE.upstream |
		on_board 'mkdir -p /mnt/linux/lib/firmware && tar -C /mnt/linux/lib/firmware -xf -'
}

check_inputs
check_target
log "modules $release and PowerVR firmware -> $board:/mnt/linux"
send_modules
send_firmware
on_board "chroot /mnt/linux depmod -a $release && sync"
on_board "sha256sum /mnt/linux/lib/firmware/powervr/rogue_36.50.54.182_v1.fw; ls /mnt/linux/lib/modules/$release/kernel/drivers/gpu/drm/imagination/"
log "done"
