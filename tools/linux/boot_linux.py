#!/usr/bin/env python3
"""Boot the Linux oracle on the VisionFive 2 over the network (plan A1.3/A1.4).

Power-cycles the board through the bridge relay, stops U-Boot's autoboot, and
fetches over HTTP the oracle kernel (`Image`), its device tree and an
initramfs, then `booti`s them. With the RAM-only initramfs
(tools/linux/build_initramfs.sh) nothing on the board's disks is touched: the
board is back on minikern at the next plain power cycle, because its saved
`bootcmd` is untouched.

The board harness of kernel/test/hil (board.py) does the power, console and
U-Boot work; this adds the Linux load (three files instead of one) and waits
for the initramfs's `rio-oracle: ready` line. Like that harness it is an
external instrument (kernel/CLAUDE.md §2, "No Python"): nothing is built from
or tested by it.

    tools/linux/boot_linux.py --base http://192.168.86.119:8780/rio-oracle

Exit status: 0 the oracle reported ready; 2 a step did not complete. The
console is written to --out as it arrives.
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                                "kernel", "test", "hil"))
import board  # noqa: E402  (the kernel's harness: power, console, U-Boot prompts)

READY = b"rio-oracle: ready"
STANDARD_ARGS = "console=ttyS0,115200 earlycon cma=128M"


def uboot_steps(base, dtb):
    """The U-Boot commands that fetch the three files into U-Boot's own
    *_addr_r slots (kernel at 0x40200000, device tree and initramfs above it,
    as the board's environment defines them); the initramfs last, so that
    ${filesize} is its size at booti."""
    return [
        ("dhcp", 30),
        (f"wget ${{kernel_addr_r}} {base}/Image", 120),
        (f"wget ${{fdt_addr_r}} {base}/{dtb}", 30),
        (f"wget ${{ramdisk_addr_r}} {base}/initramfs.cpio.gz", 60),
        ("setenv rio_initrd_size ${filesize}", 5),
    ]


def run_steps(port, steps, log):
    """Sends each command and waits for the prompt; False if one did not finish."""
    ok = True
    for command, wait in steps:
        board.send(port, command)
        if not board.read_until(port, board.PROMPT, wait, log):
            print(f"boot_linux: step did not finish: {command}", file=sys.stderr)
            ok = False
        while port.read(4096):
            pass
    return ok


def capture_until_ready(port, log, seconds, out):
    """Copies the console to out until READY appears or seconds pass."""
    deadline = time.time() + seconds
    with open(out, "wb") as live:
        live.write(bytes(log))
        while time.time() < deadline:
            chunk = port.read(4096)
            if chunk:
                log.extend(chunk)
                live.write(chunk)
                live.flush()
                if READY in log:
                    return True
    return False


def boot(base, dtb, bootargs, seconds, out):
    """Power-cycles, loads and boots Linux; True when the oracle is ready."""
    log = bytearray()
    held = board.take_the_board(0)  # one board, one user: the harness's lock
    with held, board.open_console() as port:
        board.power("POWER_DOWN")
        time.sleep(2.0)
        board.power("POWER_UP")
        if not board.read_until(port, b"Hit any key to stop autoboot", 40, log):
            print("boot_linux: never saw the autoboot prompt", file=sys.stderr)
        if not board.stop_autoboot(port, log):
            print("boot_linux: never reached a U-Boot prompt", file=sys.stderr)
            return False
        steps = uboot_steps(base, dtb) + [(f'setenv bootargs "{bootargs}"', 5)]
        ok = run_steps(port, steps, log)
        board.send(port, "booti ${kernel_addr_r} ${ramdisk_addr_r}:${rio_initrd_size} ${fdt_addr_r}")
        return capture_until_ready(port, log, seconds, out) and ok


def main():
    ap = argparse.ArgumentParser(description="Boot the Linux oracle over the network.")
    ap.add_argument("--base", default="http://192.168.86.119:8780/rio-oracle",
                    help="URL of the directory holding Image, the .dtb and initramfs.cpio.gz")
    ap.add_argument("--dtb", default="jh7110-starfive-visionfive-2-v1.3b.dtb",
                    help="device tree file name under --base")
    ap.add_argument("--args", default="", help="extra kernel command-line words")
    ap.add_argument("-t", "--seconds", type=float, default=300, help="how long to wait for ready")
    ap.add_argument("-o", "--out", default="/tmp/rio-oracle-boot.log", help="console log")
    a = ap.parse_args()
    bootargs = f"{STANDARD_ARGS} rio.time={int(time.time())} {a.args}".strip()
    ready = boot(a.base, a.dtb, bootargs, a.seconds, a.out)
    print(f"boot_linux: {'ready' if ready else 'NOT ready'}; console in {a.out}")
    sys.exit(0 if ready else 2)


if __name__ == "__main__":
    main()
