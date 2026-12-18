#!/bin/sh
# rootfs-debian.sh — the Linux oracle's glibc root filesystem (plan A1.3).
#
# Runs ON the board, in the RAM-only oracle (tools/linux/boot_linux.py), as
# root, fed over SSH by tools/linux/build_rootfs.sh:
#
#   ssh root@board 'sh -s' < tools/linux/rootfs-debian.sh
#
# Builds Debian 13 (trixie) riscv64 with debootstrap -- natively, no emulation,
# the archive's Release signature checked against debian-archive-keyring -- onto
# the partition labelled LINUX, and configures it to boot the oracle kernel:
# fstab by label, DHCP through systemd-networkd, sshd with the authorized key
# the RAM system was given, a serial console, the tools the oracle work needs
# (strace, trace-cmd, kmod, build-essential), and powervr's exp_hw_support (A3.2).
#
# It refuses any device not labelled LINUX, so minikern's ROOT (XFS, label
# ROOT) cannot be touched by mistake (docs/gpu/oracle-disk.md).
set -eu

SUITE=trixie
MIRROR=http://deb.debian.org/debian
TARGET=/mnt/linux
# dbus is named because debootstrap does not resolve "A | B" dependencies:
# systemd-resolved needs default-dbus-system-bus | dbus-system-bus (2026-12-18).
INCLUDE=openssh-server,dbus,systemd-resolved,systemd-timesyncd,ca-certificates,kmod,pciutils,strace,trace-cmd,less,vim-tiny,sudo,build-essential,git,curl,rsync,xz-utils,zstd,file,iproute2,netbase

log() { echo "rootfs: $*"; }

# the_linux_partition prints the one block device labelled LINUX, or fails.
the_linux_partition() {
	dev=$(blkid -L LINUX || true)
	[ -n "$dev" ] || { log "no partition labelled LINUX"; exit 1; }
	[ "$(blkid -s TYPE -o value "$dev")" = ext4 ] || { log "$dev is not ext4"; exit 1; }
	echo "$dev"
}

# bootstrap installs the base system and the extra packages onto TARGET.
# GNU wget, with a read timeout and retries, replaces BusyBox's for the
# downloads: BusyBox wget has no timeout, and one stalled connection to the
# mirror hung debootstrap until it gave up on the package (2026-12-18).
bootstrap() {
	apk add --no-cache -q debootstrap debian-archive-keyring gpgv perl wget
	printf 'timeout = 30\ntries = 8\nwaitretry = 5\nretry_connrefused = on\n' > /etc/wgetrc
	debootstrap --arch=riscv64 --include="$INCLUDE" \
		--keyring=/usr/share/keyrings/debian-archive-keyring.gpg "$SUITE" "$TARGET" "$MIRROR"
}

# configure_base writes hostname, hosts, fstab and the apt sources.
configure_base() {
	echo rio-oracle > "$TARGET/etc/hostname"
	printf '127.0.0.1\tlocalhost\n127.0.1.1\trio-oracle\n' > "$TARGET/etc/hosts"
	printf 'LABEL=LINUX\t/\text4\tdefaults,noatime\t0\t1\n' > "$TARGET/etc/fstab"
	printf 'deb %s %s main\ndeb %s %s-updates main\ndeb http://security.debian.org/debian-security %s-security main\n' \
		"$MIRROR" "$SUITE" "$MIRROR" "$SUITE" "$SUITE" > "$TARGET/etc/apt/sources.list"
}

# wait_online_any makes "network online" mean one link is up, not all of them:
# the board has two GMACs and one cable, and waiting for both failed the wait
# after its full two minutes on every boot ("degraded", 2026-12-18).
wait_online_any() {
	d="$TARGET/etc/systemd/system/systemd-networkd-wait-online.service.d"
	mkdir -p "$d"
	printf '[Service]\nExecStart=\nExecStart=/usr/lib/systemd/systemd-networkd-wait-online --any --timeout=60\n' \
		> "$d/rio-any-link.conf"
}

# configure_network turns on DHCP for every Ethernet port and the resolver.
# Names match end* as well as eth*: udev renames the GMACs to end0/end1, and
# with eth* alone networkd configured no port, so the first disk boots had no
# network (2026-12-18). The client identifies itself by MAC, as U-Boot and the
# RAM oracle do, so the router keeps handing the board its usual lease (.20)
# rather than a new one for networkd's default DUID identity.
configure_network() {
	mkdir -p "$TARGET/etc/systemd/network"
	printf '[Match]\nName=eth* end*\n\n[Network]\nDHCP=yes\n\n[DHCPv4]\nClientIdentifier=mac\n' \
		> "$TARGET/etc/systemd/network/20-wired.network"
	wait_online_any
	chroot "$TARGET" systemctl enable systemd-networkd systemd-resolved systemd-timesyncd ssh
}

# configure_access installs the authorized key and keeps the disk's own host key.
configure_access() {
	mkdir -p "$TARGET/root/.ssh"
	cp /root/.ssh/authorized_keys "$TARGET/root/.ssh/authorized_keys"
	chmod 700 "$TARGET/root/.ssh"
	chmod 600 "$TARGET/root/.ssh/authorized_keys"
	chroot "$TARGET" systemctl enable serial-getty@ttyS0
}

# configure_gpu lets powervr probe this core: 36.50.54.182 is not in 7.3.9's
# support table (docs/gpu/BRINGUP_LOG.md#2026-12-18-a3-1).
configure_gpu() {
	mkdir -p "$TARGET/etc/modprobe.d"
	printf '# BXE-4-32 (36.50.54.182) is not in the driver'"'"'s support table (plan A3.2).\noptions powervr exp_hw_support=1\n' \
		> "$TARGET/etc/modprobe.d/powervr.conf"
}

# configure_module_guards refuses two modules the oracle has no use for.
# "install /bin/false" also refuses an explicit modprobe, which a blacklist
# alone would allow.
#  - jh7110_trng: its probe stops CPU 0 for good (no IPI answered, RCU stall)
#    in about half the disk boots; initcall_debug caught it as the one init
#    call that never returned (docs/gpu/BRINGUP_LOG.md#2026-12-18-a1-3-trng).
#    The kernel seeds from jitter entropy without it.
#  - spi_cadence_quadspi: the QSPI NOR holds the board's SPL and U-Boot, and
#    nothing in the oracle needs to read or write it.
configure_module_guards() {
	printf '%s\n' \
		'# Modules the RIO oracle refuses (tools/linux/rootfs-debian.sh, plan A1.3).' \
		'# jh7110_trng: its probe hangs CPU 0 in about half the boots.' \
		'blacklist jh7110_trng' \
		'install jh7110_trng /bin/false' \
		'# spi_cadence_quadspi: the QSPI NOR holds SPL and U-Boot; never touched.' \
		'blacklist spi_cadence_quadspi' \
		'install spi_cadence_quadspi /bin/false' \
		> "$TARGET/etc/modprobe.d/rio-oracle-guards.conf"
}

# configure_ready prints "rio-oracle: ready" on the serial console once the
# network and sshd are up: the same line the RAM initramfs prints, so
# boot_linux.py waits for a disk boot the way it waits for a RAM one.
configure_ready() {
	cat > "$TARGET/etc/systemd/system/rio-oracle-ready.service" <<'UNIT'
[Unit]
Description=Tell the boot harness the oracle is up (RIO plan A1.3)
Wants=network-online.target
After=network-online.target ssh.service

[Service]
Type=oneshot
ExecStart=/bin/sh -c 'echo "rio-oracle: ready $(uname -r)" > /dev/ttyS0'

[Install]
WantedBy=multi-user.target
UNIT
	chroot "$TARGET" systemctl enable rio-oracle-ready.service
}

# detach_binds lazily unmounts the bind mounts of /proc, /sys and /dev, run
# on every exit: left in place, a later "rm -rf" of the target reaches the
# live /dev of the RAM system.
detach_binds() {
	for m in dev sys proc; do
		umount -l "$TARGET/$m" 2>/dev/null || true
	done
}

dev=$(the_linux_partition)
mkdir -p "$TARGET"
mountpoint -q "$TARGET" || mount "$dev" "$TARGET"
log "building Debian $SUITE riscv64 on $dev"
bootstrap
trap detach_binds EXIT
for m in proc sys dev; do mountpoint -q "$TARGET/$m" || mount --rbind "/$m" "$TARGET/$m"; done
configure_base
configure_network
configure_access
configure_gpu
configure_module_guards
configure_ready
log "done: $(chroot "$TARGET" dpkg -l | grep -c '^ii') packages, $(du -shx "$TARGET" | cut -f1)"
