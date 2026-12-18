#!/bin/sh
# /init of the oracle's RAM-only userland (tools/linux/build_initramfs.sh).
#
# Mounts the kernel filesystems, sets the clock from the command line (the
# board has no RTC: without `rio.time=<unix seconds>` it is 1970 and every TLS
# certificate check fails), brings up the first Ethernet port that gets a DHCP
# lease, installs the disk tools with apk, and starts sshd. It mounts no disk.
# The console keeps a shell for the operator; "rio-oracle: ready" on the
# console is the line a script waits for.
export PATH=/usr/sbin:/usr/bin:/sbin:/bin

log() { echo "rio-oracle: $*" > /dev/console; }

# cmdline_value prints the value of key=... on the kernel command line.
cmdline_value() {
	for word in $(cat /proc/cmdline); do
		case "$word" in "$1"=*) echo "${word#*=}" ;; esac
	done
}

mount_kernel_filesystems() {
	mount -t proc proc /proc
	mount -t sysfs sysfs /sys
	mount -t devtmpfs devtmpfs /dev 2> /dev/null
	mkdir -p /dev/pts /run /tmp
	mount -t devpts devpts /dev/pts
	mount -t tmpfs tmpfs /run
	mount -t tmpfs tmpfs /tmp
}

set_clock() {
	t=$(cmdline_value rio.time)
	[ -n "$t" ] && date -s "@$t" > /dev/null && log "clock set to $(date -u)"
}

# network_up tries each Ethernet port in turn; the first lease wins.
network_up() {
	ip link set lo up
	for dev in /sys/class/net/eth*; do
		i=$(basename "$dev")
		ip link set "$i" up
		if udhcpc -i "$i" -n -q -t 8 -T 2 > /dev/null 2>&1; then
			log "network: $i $(ip -4 -o addr show "$i" | awk '{print $4}')"
			return 0
		fi
		ip link set "$i" down
	done
	log "network: no DHCP lease on any port"
	return 1
}

install_tools() {
	if apk add --no-cache -q openssh-server xfsprogs xfsprogs-extra e2fsprogs sfdisk \
		util-linux tar coreutils > /tmp/apk.log 2>&1; then
		log "tools installed"
	else
		log "apk failed: $(tail -2 /tmp/apk.log | tr '\n' ' ')"
	fi
}

start_sshd() {
	if [ -x /usr/sbin/sshd ]; then
		/usr/sbin/sshd -E /tmp/sshd.log && log "sshd started"
	fi
}

mount_kernel_filesystems
hostname -F /etc/hostname
log "up: $(uname -r) on $(cat /proc/device-tree/model 2> /dev/null)"
set_clock
network_up && install_tools
start_sshd
log "ready"
while true; do
	/bin/sh -l < /dev/console > /dev/console 2>&1
done
