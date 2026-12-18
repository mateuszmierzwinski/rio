#!/usr/bin/env python3
"""Exercise the running system over the network and say what broke.

**The OS test for the board as it is used**: QuokkaOS on minikern, reached
through the Purple TestBed Bridge (docs/WIFI_BRIDGE.md). Nothing here reboots
the board or writes outside `/tmp/soak` on it. While the checks run, the
console is recorded, and any kernel alarm in it (`KLOCK STUCK`, `PANIC`, a
kernel `trap:`) fails the run whatever else passed.

Checks, each PASS/FAIL with its numbers:
  ping      latency over a window (loss, p50, p95, max) and its trend
  pipes     a blocking pipe carries a whole file (`cat | wc -c`), and so does
            a command's output over SSH (docs/STABILITY.md K3)
  sftp      files out and back, hash-checked, several rounds
  procs     process churn: many short programs, then parallel SSH sessions
  files     create, write, read back, rename and delete in /tmp/soak
  network   the Ethernet driver's counters before and after
              (`/proc/net/dwmac`, when the kernel has it)
"""
import argparse
import hashlib
import os
import statistics
import subprocess
import sys
import tempfile
import threading
import time

import board

BOARD_IP = os.environ.get("MINIKERN_BOARD_IP", "192.168.86.20")
SSH = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15", f"root@{BOARD_IP}"]
ALARMS = [b"KLOCK STUCK", b"RWLOCK STUCK", b"PANIC", b"\ntrap: "]
KERNEL = "/boot/minikern.bin"


def ssh(command, timeout=120, data=None):
    """Runs `command` on the board; (exit status, stdout bytes)."""
    r = subprocess.run(SSH + [command], input=data, capture_output=True, timeout=timeout)
    return r.returncode, r.stdout


class Console(threading.Thread):
    """Records the board's console while the checks run."""

    def __init__(self):
        super().__init__(daemon=True)
        self.log = bytearray()
        self.stop = False

    def run(self):
        with board.open_console() as port:
            while not self.stop:
                chunk = port.read(4096)
                if chunk:
                    self.log.extend(chunk)


def check_ping(seconds):
    """Latency over `seconds` at 5 Hz; fails on loss or a p95 over 100 ms."""
    out = subprocess.run(["ping", "-i", "0.2", "-W", "2", "-c", str(int(seconds * 5)), BOARD_IP],
                         capture_output=True, text=True).stdout
    rtts = [float(l.split("time=")[1].split()[0]) for l in out.splitlines() if "time=" in l]
    sent = int(seconds * 5)
    if not rtts:
        return False, f"0/{sent} answered"
    rtts.sort()
    p95 = rtts[int(len(rtts) * 0.95) - 1]
    loss = 100.0 * (sent - len(rtts)) / sent
    ok = loss <= 1.0 and p95 <= 100.0
    return ok, (f"{len(rtts)}/{sent} answered, p50 {statistics.median(rtts):.1f} ms, "
                f"p95 {p95:.1f} ms, max {rtts[-1]:.1f} ms")


def check_pipes():
    """The K3 checks: a whole file through a local pipe, and over SSH."""
    rc, size = ssh(f"wc -c < {KERNEL}")
    want = int(size.split()[0]) if rc == 0 and size.split() else -1
    rc, piped = ssh(f"cat {KERNEL} | wc -c")
    got_pipe = int(piped.split()[0]) if rc == 0 and piped.split() else -1
    rc, whole = ssh(f"cat {KERNEL}", timeout=300)
    ok = want > 0 and got_pipe == want and len(whole) == want
    return ok, f"file {want} B, cat|wc {got_pipe} B, over ssh {len(whole)} B"


def check_sftp(rounds):
    """Random files out and back over SFTP, compared by hash."""
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        for i in range(rounds):
            data = os.urandom(512 * 1024 + i * 4093)
            src, back = os.path.join(tmp, "out"), os.path.join(tmp, "back")
            open(src, "wb").write(data)
            batch = f"put {src} /tmp/soak/sftp{i}\nget /tmp/soak/sftp{i} {back}\nrm /tmp/soak/sftp{i}\n"
            r = subprocess.run(["sftp", "-o", "BatchMode=yes", "-b", "-", f"root@{BOARD_IP}"],
                               input=batch.encode(), capture_output=True, timeout=300)
            if r.returncode != 0 or not os.path.exists(back) or \
                    hashlib.sha256(open(back, "rb").read()).digest() != hashlib.sha256(data).digest():
                bad += 1
            if os.path.exists(back):
                os.remove(back)
    return bad == 0, f"{rounds - bad}/{rounds} round trips intact"


def check_procs(programs, sessions):
    """Many short programs in one shell, then parallel SSH sessions."""
    rc, out = ssh(f"n=0; for i in $(seq 1 {programs}); do true && n=$((n+1)); done; echo $n",
                  timeout=600)
    ran = int(out.split()[-1]) if rc == 0 and out.split() else -1
    results = []

    def one(k):
        rc2, o = ssh(f"echo session{k}; seq 1 2000 | sha256sum", timeout=180)
        results.append(rc2 == 0 and o.startswith(f"session{k}".encode()))

    threads = [threading.Thread(target=one, args=(k,)) for k in range(sessions)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    ok = ran == programs and all(results) and len(results) == sessions
    return ok, f"{ran}/{programs} programs, {sum(results)}/{sessions} parallel sessions"


def check_files(count):
    """Create, write, read back, rename and delete `count` files."""
    script = (f"cd /tmp/soak && for i in $(seq 1 {count}); do seq 1 $i > f$i; done && "
              f"for i in $(seq 1 {count}); do mv f$i g$i; done && "
              f"cat g* | wc -l && rm g* && ls | wc -l")
    rc, out = ssh(script, timeout=600)
    lines = out.split()
    want = count * (count + 1) // 2
    ok = rc == 0 and len(lines) >= 2 and int(lines[0]) == want and int(lines[1]) == 0
    return ok, f"{count} files, {lines[0] if lines else '?'} lines read back (want {want})"


def dwmac_counters():
    rc, out = ssh("cat /proc/net/dwmac 2>/dev/null")
    return out.decode(errors="replace").strip() if rc == 0 else ""


def main():
    ap = argparse.ArgumentParser(description="Exercise the running board and report.")
    ap.add_argument("--ping-seconds", type=float, default=120.0)
    ap.add_argument("--sftp-rounds", type=int, default=10)
    ap.add_argument("--programs", type=int, default=300)
    ap.add_argument("--sessions", type=int, default=8)
    ap.add_argument("--files", type=int, default=200)
    ap.add_argument("-o", "--out", default="soak-console.log")
    args = ap.parse_args()
    console = Console()
    console.start()
    ssh("rm -rf /tmp/soak; mkdir -p /tmp/soak")
    before = dwmac_counters()
    checks = [("ping", lambda: check_ping(args.ping_seconds)),
              ("pipes", check_pipes),
              ("sftp", lambda: check_sftp(args.sftp_rounds)),
              ("procs", lambda: check_procs(args.programs, args.sessions)),
              ("files", lambda: check_files(args.files)),
              ("ping after", lambda: check_ping(30))]
    failed = 0
    for name, fn in checks:
        t0 = time.time()
        try:
            ok, detail = fn()
        except subprocess.TimeoutExpired as e:
            ok, detail = False, f"timed out: {e.cmd[-1] if e.cmd else ''}"
        failed += 0 if ok else 1
        print(f"{name:11s} {'PASS' if ok else 'FAIL'}  {detail}  ({time.time() - t0:.0f} s)", flush=True)
    after = dwmac_counters()
    ssh("rm -rf /tmp/soak")
    console.stop = True
    time.sleep(0.5)
    open(args.out, "wb").write(console.log)
    alarms = sorted({a.strip().decode() for a in ALARMS if a in console.log})
    print(f"console     {'FAIL' if alarms else 'PASS'}  {len(console.log)} B recorded"
          + (f", alarms: {', '.join(alarms)}" if alarms else "") + f"  ({args.out})")
    if before or after:
        print("dwmac before:\n  " + before.replace("\n", "\n  ") + "\ndwmac after:\n  " + after.replace("\n", "\n  "))
    failed += 1 if alarms else 0
    print("soak: " + ("all checks passed" if failed == 0 else f"{failed} check(s) failed"))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
