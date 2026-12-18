#!/bin/sh
# boot_board.sh — one host command boots the board into either kernel (plan A1.4).
#
#   tools/linux/boot_board.sh minikern     # QuokkaOS from the NVMe, proven by the Go gate
#   tools/linux/boot_board.sh linux        # the Linux oracle on its Debian disk root (p3)
#   tools/linux/boot_board.sh linux-ram    # the Linux oracle from RAM only (touches no disk)
#
# Nothing on the board is changed to switch: U-Boot's saved bootcmd boots
# minikern, so "minikern" is a plain relay power cycle; "linux" and
# "linux-ram" stop autoboot and netboot the oracle kernel for that one boot
# (boot_linux.py). Every path ends in a check, not a timer:
#   minikern  — gen_goregress.sh: power cycle, then the full Go regression gate
#               (services, ports, every Go program, NanoG) over SSH with a pinned key;
#   linux*    — the "rio-oracle: ready" line on the console, then (linux) uname over
#               SSH with the disk root's pinned key (.cache/linux-oracle/known_hosts_disk).
#
# Exit status: 0 the board is up in the kernel asked for, 1 it is not, 2 usage.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
board=${RIO_BOARD:-192.168.86.20}
linux_root=eea814c0-a23f-4143-8fc2-2004f9ee1501 # PARTUUID of p3, LABEL=LINUX (docs/gpu/oracle-disk.md)
out=${RIO_BOOT_LOG:-/tmp/rio-boot-board.log}

usage() {
	echo "usage: $0 minikern|linux|linux-ram" >&2
	exit 2
}

# linux_uname asks the disk-rooted oracle for its kernel over pinned SSH.
linux_uname() {
	ssh -o BatchMode=yes -o ConnectTimeout=15 \
		-o UserKnownHostsFile="$root/.cache/linux-oracle/known_hosts_disk" \
		-o StrictHostKeyChecking=yes "root@$board" 'uname -sr'
}

boot_minikern() {
	"$root/gen_goregress.sh"
}

boot_linux_disk() {
	python3 "$root/tools/linux/boot_linux.py" --root "$linux_root" -t 300 -o "$out" || return 1
	sleep 3
	linux_uname
}

boot_linux_ram() {
	python3 "$root/tools/linux/boot_linux.py" -t 300 -o "$out"
}

[ $# -eq 1 ] || usage
case "$1" in
minikern) boot_minikern ;;
linux) boot_linux_disk ;;
linux-ram) boot_linux_ram ;;
*) usage ;;
esac || { echo "boot_board: $1 did not come up (console: $out)" >&2; exit 1; }
echo "boot_board: $1 is up"
