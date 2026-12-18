#!/bin/sh
# build_initramfs.sh — a RAM-only Linux userland for the oracle kernel (plan A1.3).
#
# Alpine's riscv64 minirootfs (signed, sha256-pinned below) plus an /init that
# brings up the board's network by DHCP, installs the disk tools with apk, and
# starts sshd with this laptop's key. Booted with the oracle kernel over the
# network (tools/linux/boot_linux.py), it touches no disk until told to: it is
# how the NVMe is repartitioned and how minikern's ROOT is backed up and
# restored (docs/gpu/oracle-disk.md).
#
#   tools/linux/build_initramfs.sh       # -> .cache/linux-oracle/initramfs.cpio.gz
#
# Its SSH host key is generated once and kept in .cache/linux-oracle/ramfs-keys
# (gitignored), so the RAM system has a stable identity; it is trusted through
# its own known_hosts file (.cache/linux-oracle/known_hosts), never the user's,
# because the board answers on the same address under minikern with another key.
set -eu

ALPINE=3.25.1
TARBALL=alpine-minirootfs-$ALPINE-riscv64.tar.gz
TARBALL_SHA256=a063c755016f21902d3fee36674737e9dffd2008b610eeefe59221512c93cd72
URL=https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/riscv64/$TARBALL

root=$(cd "$(dirname "$0")/../.." && pwd)
cache=${RIO_ALPINE_CACHE:-$HOME/.cache/rio-alpine}
state="$root/.cache/linux-oracle"
keys="$state/ramfs-keys"
work="$state/initramfs-tree"
out="$state/initramfs.cpio.gz"
pubkey=${RIO_ORACLE_PUBKEY:-$HOME/.ssh/id_ed25519.pub}

# fetch_tarball downloads the minirootfs once and checks the pinned sha256.
fetch_tarball() {
	mkdir -p "$cache"
	[ -f "$cache/$TARBALL" ] || curl -sSfL -o "$cache/$TARBALL" "$URL"
	got=$(sha256sum "$cache/$TARBALL" | cut -d' ' -f1)
	[ "$got" = "$TARBALL_SHA256" ] || { echo "build_initramfs: $TARBALL sha256 $got, expected $TARBALL_SHA256" >&2; exit 1; }
}

# host_key makes the RAM system's SSH host key once and records it as trusted.
host_key() {
	mkdir -p "$keys"
	[ -f "$keys/ssh_host_ed25519_key" ] || ssh-keygen -q -t ed25519 -N '' -C rio-oracle-ram -f "$keys/ssh_host_ed25519_key"
	printf '192.168.86.20 %s\n' "$(cut -d' ' -f1,2 "$keys/ssh_host_ed25519_key.pub")" > "$state/known_hosts"
}

# make_tree lays out the rootfs, /init, the host key and the authorized key.
make_tree() {
	rm -rf "$work"
	mkdir -p "$work"
	tar -xzf "$cache/$TARBALL" -C "$work"
	cp "$root/tools/linux/initramfs-init.sh" "$work/init"
	chmod 755 "$work/init"
	mkdir -p "$work/etc/ssh" "$work/root/.ssh"
	cp "$keys/ssh_host_ed25519_key" "$keys/ssh_host_ed25519_key.pub" "$work/etc/ssh/"
	chmod 600 "$work/etc/ssh/ssh_host_ed25519_key"
	cp "$pubkey" "$work/root/.ssh/authorized_keys"
	chmod 700 "$work/root/.ssh"
	chmod 600 "$work/root/.ssh/authorized_keys"
	echo rio-oracle-ram > "$work/etc/hostname"
}

# pack writes the newc cpio with every file owned by root (built as a user).
pack() {
	(cd "$work" && find . -print0 | sort -z | cpio --null -o -H newc -R 0:0 --quiet) | gzip -9n > "$out"
}

fetch_tarball
host_key
make_tree
pack
echo "build_initramfs: $out ($(du -h "$out" | cut -f1), sha256 $(sha256sum "$out" | cut -d' ' -f1))"
