#!/bin/sh
# build_oracle_userland.sh — the Linux oracle's GPU userland, built on the board (plan A6.2, A6.3).
#
#   tools/linux/build_oracle_userland.sh [board]     # board defaults to 192.168.86.20
#
# The board must be running the disk oracle (tools/linux/boot_board.sh linux).
# This fetches the pinned source tarballs into .cache/linux-oracle/src (once),
# refuses any whose sha256 differs from the pin below, sends them over SSH
# (the disk root's pinned host key), and runs oracle-userland-board.sh there,
# which builds natively and installs to /usr/local.
#
# Pins (docs/gpu/versions.md):
#   Mesa 26.3.2 (plan A6.1/A6.3) — PGP-signed by Dylan Baker (71C4 B756 20BC
#     7570 8B4B DB25 4C95 FAAB 3EB0 73EC), checked when the pin was taken;
#   libdrm 2.4.134 — also PGP-signed by Simon Ser (34FF 9526 CFEF 0E97 A340
#     E2E4 0FDE 7BE0 E88F 5E48), checked when the pin was taken;
#   Vulkan-Headers, Vulkan-Loader, Vulkan-Tools v1.4.341 — GitHub tag archives;
#     the headers' hash equals @vulkan_headers in MODULE.bazel.
set -eu

board=${1:-192.168.86.20}
root=$(cd "$(dirname "$0")/../.." && pwd)
src="$root/.cache/linux-oracle/src"
known="$root/.cache/linux-oracle/known_hosts_disk"

log() { echo "build_oracle_userland: $*"; }
fail() { log "$*"; exit 1; }

# pins: one "file sha256 url" per line.
pins() {
	cat <<'PINS'
libdrm-2.4.134.tar.xz ac5e74d157830eb8bee44c6a6bf3ad49774ef0dd2a72bdad74a8f20308b52a95 https://dri.freedesktop.org/libdrm/libdrm-2.4.134.tar.xz
Vulkan-Headers-1.4.341.tar.gz 8876aad926b2e72bdefddc34885472d5332e2d20aa3ed57313466f0bc982cf3f https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.341.tar.gz
Vulkan-Loader-1.4.341.tar.gz 9a8c6f1aace4a03641429a09bc823073f2375abf2d62ac5a4d38c46e732b2d85 https://github.com/KhronosGroup/Vulkan-Loader/archive/refs/tags/v1.4.341.tar.gz
Vulkan-Tools-1.4.341.tar.gz a7d94a95e8c4b4331ab291638b16d1ce622cee9a1e65389790af3d3fbe2f98b7 https://github.com/KhronosGroup/Vulkan-Tools/archive/refs/tags/v1.4.341.tar.gz
mesa-26.3.2.tar.xz a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d https://archive.mesa3d.org/mesa-26.3.2.tar.xz
PINS
}

# fetch_and_check downloads what is missing and refuses a wrong hash.
fetch_and_check() {
	mkdir -p "$src"
	pins | while read -r file sum url; do
		[ -f "$src/$file" ] || curl -sfL -o "$src/$file" "$url" || fail "cannot fetch $url"
		got=$(sha256sum "$src/$file" | cut -d' ' -f1)
		[ "$got" = "$sum" ] || fail "$file: sha256 $got, pinned $sum"
	done
}

# on_board runs a command in the disk oracle, its host key pinned.
on_board() {
	ssh -o BatchMode=yes -o UserKnownHostsFile="$known" -o StrictHostKeyChecking=yes "root@$board" "$@"
}

fetch_and_check
on_board 'test "$(findmnt -no LABEL /)" = LINUX' || fail "$board is not running the disk oracle"
log "sources checked; sending them to $board"
pins | cut -d' ' -f1 | tar -C "$src" -cf - -T - | on_board 'rm -rf /root/rio-src && mkdir -p /root/rio-src && tar -C /root/rio-src -xf -'
on_board 'cat > /root/oracle-userland-board.sh && sh /root/oracle-userland-board.sh' \
	< "$root/tools/linux/oracle-userland-board.sh"
