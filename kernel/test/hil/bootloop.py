#!/usr/bin/env python3
"""Power-cycle the installed system N times and say how each boot went.

**The stability test for the board as it is used**, rather than a netbooted
test kernel: the VisionFive 2 boots QuokkaOS from its NVMe, which is the live
system and the operator's data, so nothing here writes to it. Each round cuts
the power through the bridge's relay, captures the console from power-on (the
connection is opened first, so no line is lost), and then asks the network:
ping, and an SSH login.

A round **passes** when the boot reached `runlevel default is up`, printed no
alarm (`KLOCK STUCK`, `RWLOCK STUCK`, `PANIC`, a kernel `trap:`), and the board
answered ping and SSH. Every boot's log is kept under the output directory, so
a failure can be read rather than reproduced.

Needs the bridge (docs/WIFI_BRIDGE.md) and an SSH key the board accepts.
"""
import argparse
import os
import re
import signal
import subprocess
import sys
import time

import board

BOARD_IP = os.environ.get("MINIKERN_BOARD_IP", "192.168.86.20")

# Lines that mean the kernel is in trouble, whatever else the boot did.
ALARMS = [b"KLOCK STUCK", b"RWLOCK STUCK", b"PANIC", b"\ntrap: ", b"\r\ntrap: "]
UP = b"runlevel default is up"
DHCP = re.compile(rb"\[(\d+:\d+:\d+\.\d+)\] I net: eth0 \d+\.\d+\.\d+\.\d+/\d+ gw")


def this_boot(log):
    """The part of `log` from this boot's firmware banner on.

    **Not the whole capture**: the bridge can still be sending the previous
    boot's late lines when the power is cut, and a `runlevel default is up`
    among them ended a capture 15 s into the next boot, before anything of it
    was known (2026-12-16, round 14 of the final loop)."""
    at = log.rfind(b"U-Boot SPL")
    return bytes(log[at:]) if at >= 0 else b""


def capture_boot(seconds, out_path):
    """Power-cycles and records the console for `seconds` from power-on."""
    log = bytearray()
    with board.open_console() as port:
        board.power("POWER_DOWN")
        try:
            time.sleep(4.0)
        finally:
            # **Never left off**: a loop stopped here (SIGTERM, Ctrl-C) left the
            # rail HIGH and the board unpowered (2026-12-16).
            board.power("POWER_UP")
        deadline = time.time() + seconds
        while time.time() < deadline:
            chunk = port.read(4096)
            if chunk:
                log.extend(chunk)
                if UP in this_boot(log) and time.time() < deadline - 15:
                    deadline = time.time() + 15  # a little after "up", for late alarms
    with open(out_path, "wb") as f:
        f.write(log)
    return bytes(log)


def answers(seconds):
    """Whether the board answers ping within `seconds`, and on which of up to
    four SSH tries it let us in (0: none)."""
    deadline = time.time() + seconds
    pinged = False
    while time.time() < deadline and not pinged:
        pinged = subprocess.run(["ping", "-c1", "-W2", BOARD_IP],
                                stdout=subprocess.DEVNULL).returncode == 0
    tries = 0
    while tries < 4:
        tries += 1
        ok = subprocess.run(["timeout", "25", "ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15",
                             f"root@{BOARD_IP}", "true"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
        if ok:
            return pinged, tries
        time.sleep(5)
    return pinged, 0  # 0: never logged in


def judge(log, pinged, ssh):
    """One round's verdict: (passed, a short reason, the DHCP time), from this
    boot's part of the log only."""
    log = this_boot(log)
    alarms = [a.strip().decode() for a in ALARMS if a in log]
    m = DHCP.search(log)
    dhcp = m.group(1).decode() if m else "-"
    if alarms:
        return False, "alarm: " + ", ".join(sorted(set(alarms))), dhcp
    if UP not in log:
        return False, "never reached runlevel default", dhcp
    if not pinged or not ssh:
        return False, f"network: ping {pinged}, ssh failed 4 tries", dhcp
    return True, "ok" if ssh == 1 else f"ok (ssh on try {ssh})", dhcp


def main():
    ap = argparse.ArgumentParser(description="Power-cycle the installed system and check each boot.")
    ap.add_argument("-n", "--rounds", type=int, default=10)
    ap.add_argument("-t", "--seconds", type=float, default=90.0,
                    help="console capture per boot (default 90)")
    ap.add_argument("-o", "--out", default="bootloop", help="directory for the logs")
    args = ap.parse_args()
    # SIGTERM as an exception, so `capture_boot`'s finally restores the power.
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    os.makedirs(args.out, exist_ok=True)
    held = board.take_the_board(0.0)
    failed = 0
    for i in range(1, args.rounds + 1):
        path = os.path.join(args.out, f"boot{i:03d}.log")
        log = capture_boot(args.seconds, path)
        pinged, ssh = answers(60)
        ok, why, dhcp = judge(log, pinged, ssh)
        failed += 0 if ok else 1
        print(f"round {i:3d}: {'PASS' if ok else 'FAIL'}  dhcp at {dhcp}  {why}  ({path})", flush=True)
    held.close()
    print(f"{args.rounds - failed}/{args.rounds} rounds passed")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
