#!/usr/bin/env python3
"""Load the running board from every side at once, for hours, and catch a hang.

`soak.py` runs one check after another and proves each works; this runs them
all **at the same time**, for as long as it is told, because the failures a
kernel hides are the ones that need several things happening together for a
long time: a race between harts, a leak that takes an hour to matter, a lock
held across a device wait while the network is busy.

Every workload loops until the deadline and checks its own result, so a
failure is a counted event with its detail, not the end of the run:

  race      `racestress`: four harts allocating, channels, interfaces, a mutex
            and atomics, every result checked (the ROADMAP §0 reproducer)
  alloc     `allocstress`: the collector and fresh pages, every page read back
  gosys     `pipego` + `procgo` + `manyfds` + `exitrace`: fork/exec through
            pipes and epoll, /proc, 37 sockets in one program's poller (K14),
            and an exit while threads are being made (K15)
  shell     process churn in the shell, and a pipeline whose hash is known
  files     create, write, rename, read back and delete in /tmp/stress/files
  sftp      random files out and back, hash-checked
  bulk      the kernel image over SSH, hash-checked (board -> host)
  logins    bursts of parallel SSH logins (key exchange, pty-less sessions)
  echo      `echostress` on the board: TCP and UDP echo plus two loopback
            clients that check every byte (127.0.0.1), paced 20 ms a round —
            flat out, four of them opened ~140 connections a second and the
            stress was of the harness's making; its FAIL line is a failure
  tcp/udp   this machine hammers that echo over the network, checking bytes

Watched the whole time:

  ping      5 Hz; loss and latency per minute
  watchdog  no ping and no SSH for --hang-after seconds is a **hang**: the
            bridge is checked (so a dead bridge is not blamed on the board),
            the console tail is kept, and with --recover the board is
            power-cycled and the run goes on
  console   the board's console, recorded; `KLOCK STUCK`, `RWLOCK STUCK`,
            `PANIC` or a kernel `trap:` is an alarm
  samples   every minute: free memory, load, the worst kernel-lock hold,
            processes, temperature and the TCP stack's counters
            (/proc/net/stack) -> stress.tsv, so a leak or drift shows as a
            trend

Nothing here writes outside /tmp/stress on the board (its NVMe holds the
operator's data). The programs are staged there first (`--stage`).
"""
import argparse
import hashlib
import json
import os
import random
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time

import board

BOARD_IP = os.environ.get("MINIKERN_BOARD_IP", "192.168.86.20")
BRIDGE_IP = os.environ.get("MINIKERN_BRIDGE_IP", "192.168.86.29")
SSH = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=30", "-o", "ServerAliveInterval=15",
       "-o", "ServerAliveCountMax=4", f"root@{BOARD_IP}"]
ALARMS = [b"KLOCK STUCK", b"RWLOCK STUCK", b"PANIC", b"\ntrap: ", b"sched: REFUSED", b"was not ended", b"sched:   spawned by"]
DIR = "/tmp/stress"
ECHO_TCP, ECHO_UDP = 7300, 7301
PROGRAMS = ["racestress", "allocstress", "pipego", "procgo", "manyfds", "exitrace", "echostress"]
USERLAND = "//kernel/src/userland"


def ssh(command, timeout=300, data=None):
    """Runs `command` on the board: (exit status, stdout bytes); -1 on a timeout."""
    try:
        r = subprocess.run(SSH + [command], input=data, capture_output=True, timeout=timeout)
        return r.returncode, r.stdout
    except subprocess.TimeoutExpired:
        return -1, b""


class Run:
    """What every worker shares: the deadline, the event log and the tallies."""

    def __init__(self, out_dir, seconds):
        self.out_dir = out_dir
        self.deadline = time.time() + seconds
        self.stop = threading.Event()
        self.paused = threading.Event()  # set while the board is being recovered
        self.lock = threading.Lock()
        self.tally = {}
        self.events = open(os.path.join(out_dir, "events.log"), "a", buffering=1)

    def going(self):
        return not self.stop.is_set() and time.time() < self.deadline

    def note(self, worker, ok, detail=""):
        """Counts one result; a failure is also an event with its detail."""
        with self.lock:
            t = self.tally.setdefault(worker, {"ok": 0, "fail": 0, "first_fail": ""})
            t["ok" if ok else "fail"] += 1
            if not ok and not t["first_fail"]:
                t["first_fail"] = detail
        if not ok:
            self.event(f"FAIL {worker}: {detail}")

    def event(self, line):
        stamp = time.strftime("%Y-%m-%d %H:%M:%S")
        self.events.write(f"{stamp} {line}\n")
        print(f"{stamp} {line}", flush=True)

    def wait_if_paused(self):
        while self.paused.is_set() and self.going():
            time.sleep(1)


# ── the workloads ───────────────────────────────────────────────────────────

def looped(run, name, one, pause=0.0):
    """Runs `one()` -> (ok, detail) until the deadline, tallying each."""
    while run.going():
        run.wait_if_paused()
        if not run.going():
            break
        try:
            ok, detail = one()
        except Exception as e:  # a worker must never die silently
            ok, detail = False, f"{type(e).__name__}: {e}"
        if run.paused.is_set():
            continue  # the board went away mid-step: not this worker's failure
        run.note(name, ok, detail)
        if pause or not ok:
            time.sleep(max(pause, 1.0 if not ok else 0.0))  # a refusal is not retried flat out


def program(command, want, timeout):
    """A board program: passes on exit 0 with `want` in its output."""
    def one():
        rc, out = ssh(command, timeout=timeout)
        text = out.decode(errors="replace")
        if rc == 0 and want in text:
            return True, ""
        last = text.strip().splitlines()[-1:] or ["(no output)"]
        return False, f"exit {rc}: {last[0][:160]}"
    return one


def shell_one():
    want = hashlib.sha256("".join(f"{i}\n" for i in range(1, 20001)).encode()).hexdigest()
    rc, out = ssh("n=0; for i in $(seq 1 200); do true && n=$((n+1)); done; echo $n; seq 1 20000 | sha256sum",
                  timeout=300)
    lines = out.decode(errors="replace").split()
    ok = rc == 0 and len(lines) >= 2 and lines[0] == "200" and lines[1] == want
    return ok, f"exit {rc}: {' '.join(lines[:2])[:120]}"


def files_one():
    count = 150
    script = (f"mkdir -p {DIR}/files && cd {DIR}/files && rm -f f* g* && "
              f"for i in $(seq 1 {count}); do seq 1 $i > f$i; done && "
              f"for i in $(seq 1 {count}); do mv f$i g$i; done && "
              f"cat g* | wc -l && rm g* && ls | wc -l")
    rc, out = ssh(script, timeout=600)
    lines = out.split()
    want = count * (count + 1) // 2
    ok = rc == 0 and len(lines) >= 2 and int(lines[0]) == want and int(lines[1]) == 0
    return ok, f"exit {rc}: {out[:80]!r}"


def sftp_one():
    data = os.urandom(random.randint(256 * 1024, 2 * 1024 * 1024))
    with tempfile.TemporaryDirectory() as tmp:
        src, back = os.path.join(tmp, "out"), os.path.join(tmp, "back")
        open(src, "wb").write(data)
        name = f"{DIR}/sftp{threading.get_ident() % 1000}"
        batch = f"put {src} {name}\nget {name} {back}\nrm {name}\n"
        try:
            r = subprocess.run(["sftp", "-o", "BatchMode=yes", "-b", "-", f"root@{BOARD_IP}"],
                               input=batch.encode(), capture_output=True, timeout=600)
        except subprocess.TimeoutExpired:
            return False, "timed out"
        got = open(back, "rb").read() if os.path.exists(back) else b""
    ok = r.returncode == 0 and got == data
    return ok, f"exit {r.returncode}, {len(got)}/{len(data)} B back intact={got == data}"


def bulk_one(want_hash):
    rc, out = ssh("cat /boot/minikern.bin", timeout=300)
    ok = rc == 0 and hashlib.sha256(out).hexdigest() == want_hash
    return ok, f"exit {rc}, {len(out)} B"


def logins_one():
    results = []

    def login(k):
        rc, out = ssh(f"echo login{k}", timeout=120)
        results.append(rc == 0 and out.strip() == f"login{k}".encode())

    threads = [threading.Thread(target=login, args=(k,)) for k in range(6)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    return all(results), f"{sum(results)}/6 logins"


def tcp_echo_one():
    """One connection: random bytes out, half-close, every byte back."""
    data = os.urandom(random.randint(4096, 256 * 1024))
    got = bytearray()
    with socket.create_connection((BOARD_IP, ECHO_TCP), timeout=30) as s:
        s.settimeout(60)
        sender = threading.Thread(target=lambda: (s.sendall(data), s.shutdown(socket.SHUT_WR)))
        sender.start()
        while True:
            chunk = s.recv(65536)
            if not chunk:
                break
            got.extend(chunk)
        sender.join()
    return bytes(got) == data, f"{len(got)}/{len(data)} B back"


def udp_echo(run):
    """20 datagrams a second; counts the ones that come back intact."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(2.0)
    while run.going():
        run.wait_if_paused()
        payload = os.urandom(random.randint(64, 1400))
        try:
            sock.sendto(payload, (BOARD_IP, ECHO_UDP))
            back, _ = sock.recvfrom(2048)
            ok = back == payload
        except OSError:
            ok = False
        if not run.paused.is_set():
            # datagrams may be lost on Wi-Fi: counted, judged as a rate later
            with run.lock:
                t = run.tally.setdefault("udp", {"ok": 0, "fail": 0, "first_fail": ""})
                t["ok" if ok else "fail"] += 1
        time.sleep(0.05)


def echo_server(run, seconds):
    """Keeps `echostress` running on the board and reads its status lines.

    A FAIL line, an early exit or 90 s without a status line (it prints
    every 30 s) is a failure; it is then started again."""
    while run.going():
        run.wait_if_paused()
        left = max(60, int(run.deadline - time.time()) + 60)
        p = subprocess.Popen(SSH + [f"{DIR}/echostress -loop 2 -pace 20ms -for {left}s"], stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT)
        last = [time.time()]
        watcher = threading.Thread(target=echo_watch, args=(run, p, last), daemon=True)
        watcher.start()
        while p.poll() is None and run.going():
            if time.time() - last[0] > 90 and not run.paused.is_set():
                run.note("echo", False, "no status line for 90 s")
                p.kill()
                break
            time.sleep(2)
        if p.poll() is None:
            p.kill()
        p.wait()
        if run.going() and not run.paused.is_set() and p.returncode not in (0, -9):
            run.note("echo", False, f"echostress exited {p.returncode}")
        time.sleep(3)


def echo_watch(run, p, last):
    for raw in p.stdout:
        line = raw.decode(errors="replace").strip()
        last[0] = time.time()
        if "FAIL" in line:
            run.note("echo", False, line[:200])
        elif " loop_rounds " in line:
            run.note("echo", True)
            with run.lock:
                run.tally["echo"]["last_status"] = line


# ── watching ────────────────────────────────────────────────────────────────

class Pinger(threading.Thread):
    """5 Hz pings; keeps the RTTs per minute and the last answer's time."""

    def __init__(self, run):
        super().__init__(daemon=True)
        self.run_ = run
        self.last_reply = time.time()
        self.minutes = []  # (start, sent, rtts)
        self.current = [time.time(), 0, []]

    def run(self):
        p = subprocess.Popen(["ping", "-n", "-i", "0.2", "-W", "2", "-O", BOARD_IP], stdout=subprocess.PIPE,
                             text=True)
        for line in p.stdout:
            if not self.run_.going():
                break
            if "time=" in line:
                self.last_reply = time.time()
                self.current[2].append(float(line.split("time=")[1].split()[0]))
            if "icmp_seq" in line:
                self.current[1] += 1
            if time.time() - self.current[0] >= 60:
                self.minutes.append(tuple(self.current))
                self.current = [time.time(), 0, []]
        p.kill()


def answers_ping(host, tries=3):
    for _ in range(tries):
        if subprocess.run(["ping", "-c1", "-W2", host], stdout=subprocess.DEVNULL).returncode == 0:
            return True
    return False


def watchdog(run, pinger, console, hang_after, recover, stage_fn):
    """Declares a hang when neither ping nor SSH answers for `hang_after` s."""
    while run.going():
        time.sleep(5)
        if time.time() - pinger.last_reply < 20:
            continue
        silent_since = pinger.last_reply
        rc, _ = ssh("true", timeout=30)
        if rc == 0:
            run.event("watchdog: no ping for 20 s but SSH answers (network, not a hang)")
            pinger.last_reply = time.time()
            continue
        while run.going() and time.time() - silent_since < hang_after:
            if time.time() - pinger.last_reply < 5 or ssh("true", timeout=20)[0] == 0:
                break
            time.sleep(5)
        else:
            if not run.going():
                return
            declare_hang(run, console, silent_since, recover, stage_fn)
            pinger.last_reply = time.time()
            continue
        run.event(f"watchdog: board silent {time.time() - silent_since:.0f} s, then answered")


def declare_hang(run, console, since, recover, stage_fn):
    bridge = answers_ping(BRIDGE_IP)
    tail = bytes(console.log[-6000:]) if console else b""
    n = run.tally.setdefault("HANG", {"ok": 0, "fail": 0, "first_fail": ""})["fail"] + 1
    path = os.path.join(run.out_dir, f"hang{n}_console.log")
    open(path, "wb").write(tail)
    run.note("HANG", False, f"board silent since {time.strftime('%H:%M:%S', time.localtime(since))}; "
                            f"bridge {'answers' if bridge else 'SILENT too'}; console tail {path}")
    if not bridge:
        run.event("hang: the bridge is silent as well - the bridge, not the board, may be at fault")
    if recover and bridge:
        run.paused.set()
        run.event("hang: power-cycling the board")
        board.power("POWER_DOWN")
        try:
            time.sleep(4)
        finally:
            board.power("POWER_UP")
        deadline = time.time() + 240
        while time.time() < deadline and ssh("true", timeout=20)[0] != 0:
            time.sleep(10)
        run.event("hang: board back" if ssh("true", timeout=20)[0] == 0 else "hang: board did NOT come back")
        stage_fn()
        run.paused.clear()


class Console(threading.Thread):
    """Records the console and reports each alarm line as it appears."""

    def __init__(self, run):
        super().__init__(daemon=True)
        self.run_ = run
        self.log = bytearray()

    def run(self):
        seen = 0
        try:
            port = board.open_console()
        except Exception as e:
            self.run_.event(f"console: not recorded ({e})")
            return
        with port:
            while self.run_.going():
                chunk = port.read(4096)
                if not chunk:
                    continue
                self.log.extend(chunk)
                for alarm in ALARMS:
                    at = self.log.find(alarm, max(0, seen - 64))
                    if at >= 0:
                        line = bytes(self.log[at:at + 200]).split(b"\n")[0 if alarm[0] != 10 else 1]
                        self.run_.note("console", False, f"alarm: {line.decode(errors='replace')}")
                seen = len(self.log)


def sample(run, path):
    """Every minute: memory, load, locks, processes, temperature, TCP."""
    cols = None
    with open(path, "a", buffering=1) as f:
        while run.going():
            if not run.paused.is_set():
                row = read_sample()
                if row:
                    if cols is None:
                        cols = list(row)
                        f.write("time\t" + "\t".join(cols) + "\n")
                    f.write(time.strftime("%H:%M:%S") + "\t" + "\t".join(str(row.get(c, "")) for c in cols) + "\n")
            for _ in range(60):
                if not run.going():
                    break
                time.sleep(1)


def read_sample():
    rc, out = ssh("grep -E '^(MemFree|MemTotal)' /proc/meminfo; echo LOAD $(cat /proc/loadavg); "
                  "echo PROCS $(ls /proc | grep -c '^[0-9]'); grep -iE 'worst|max' /proc/klock | head -3; "
                  "head -3 /proc/thermal; cat /proc/net/stack", timeout=60)
    if rc != 0:
        return None
    row = {}
    for line in out.decode(errors="replace").splitlines():
        parts = line.replace(":", " ").split()
        if not parts:
            continue
        if parts[0] == "MemFree":
            row["memfree_kb"] = int(parts[1])
        elif parts[0] == "LOAD":
            row["load1"] = parts[1]
        elif parts[0] == "PROCS":
            row["procs"] = parts[1]
        elif parts[0].startswith("tcp_") and len(parts) == 2 or parts[0] in ("lo_packets", "drop_loop_full"):
            row[parts[0]] = parts[1]
        elif "worst" in line.lower() or "max" in line.lower() or "temp" in line.lower():
            row.setdefault("klock_thermal", "")
            row["klock_thermal"] += line.strip()[:60] + " | "
    return row


# ── setting up and reporting ────────────────────────────────────────────────

def stage(run=None):
    """Builds the stress programs and puts them in /tmp/stress on the board."""
    root = subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True,
                          cwd=os.path.dirname(os.path.abspath(__file__))).stdout.strip()
    targets = [f"{USERLAND}/{p}" for p in PROGRAMS]
    subprocess.run(["bazel", "build"] + targets, cwd=root, check=True, capture_output=True)
    batch = ""
    for p, t in zip(PROGRAMS, targets):
        f = subprocess.run(["bazel", "cquery", "--output=files", t], cwd=root, capture_output=True,
                           text=True).stdout.strip()
        batch += f"put {os.path.join(root, f)} {DIR}/{p}\n"
    ssh(f"mkdir -p {DIR}")
    subprocess.run(["sftp", "-o", "BatchMode=yes", "-b", "-", f"root@{BOARD_IP}"], input=batch.encode(),
                   capture_output=True, check=True, timeout=600)
    ssh(f"chmod 755 {DIR}/*")


def mem_free_kb():
    rc, out = ssh("grep MemFree /proc/meminfo", timeout=60)
    return int(out.split()[1]) if rc == 0 and len(out.split()) > 1 else -1


def ping_summary(minutes):
    rtts = sorted(r for m in minutes for r in m[2])
    sent = sum(m[1] for m in minutes)
    if not rtts or not sent:
        return "no pings recorded"
    worst = max(minutes, key=lambda m: (m[1] - len(m[2])) / max(1, m[1]))
    return (f"{len(rtts)}/{sent} answered ({100.0 * (sent - len(rtts)) / sent:.2f}% lost), "
            f"p50 {statistics.median(rtts):.1f} ms, p95 {rtts[int(len(rtts) * 0.95) - 1]:.1f} ms, "
            f"p99 {rtts[int(len(rtts) * 0.99) - 1]:.1f} ms, max {rtts[-1]:.1f} ms; worst minute "
            f"{len(worst[2])}/{worst[1]} at {time.strftime('%H:%M', time.localtime(worst[0]))}")


def report(run, pinger, console, mem_before, mem_after, started):
    hours = (time.time() - started) / 3600
    print(f"\n=== stress: {hours:.2f} h ===", flush=True)
    failed = False
    for name in sorted(run.tally):
        t = run.tally[name]
        bad = t["fail"] > 0 and name != "udp"
        failed |= bad
        print(f"{name:8s} {'FAIL' if bad else 'PASS'}  {t['ok']} ok, {t['fail']} failed"
              + (f"  first: {t['first_fail']}" if t["first_fail"] else ""), flush=True)
    udp = run.tally.get("udp", {"ok": 0, "fail": 0})
    udp_loss = 100.0 * udp["fail"] / max(1, udp["ok"] + udp["fail"])
    print(f"udp      {'FAIL' if udp_loss > 1.0 else 'PASS'}  {udp_loss:.2f}% not echoed (limit 1%)")
    failed |= udp_loss > 1.0
    print(f"ping     {ping_summary(pinger.minutes)}")
    drift = (mem_before - mem_after) / 1024 if mem_before > 0 and mem_after > 0 else float("nan")
    leak = drift > 64
    failed |= leak
    print(f"memory   {'FAIL' if leak else 'PASS'}  free {mem_before // 1024} MiB before, "
          f"{mem_after // 1024} MiB after load and 60 s settling (drift {drift:.0f} MiB, limit 64)")
    print(f"console  {len(console.log)} B recorded ({run.out_dir}/console.log)")
    print("stress: " + ("FAILED" if failed else "all checks passed"), flush=True)
    summary = {"hours": hours, "tally": run.tally, "udp_loss_pct": udp_loss, "mem_before_kb": mem_before,
               "mem_after_kb": mem_after, "ping": ping_summary(pinger.minutes), "failed": failed}
    json.dump(summary, open(os.path.join(run.out_dir, "summary.json"), "w"), indent=1)
    return 1 if failed else 0


def probe_logins(run):
    """A fresh login every 20 s, timed: the event log then says when new
    sessions stopped being served, even while every worker is failing."""
    while run.going():
        t0 = time.time()
        rc, _ = ssh("true", timeout=60)
        took = time.time() - t0
        if not run.paused.is_set():
            run.note("probe", rc == 0 and took < 10, f"login rc {rc} in {took:.1f} s")
        time.sleep(max(0.0, 20 - took))


def start_workers(run, kernel_hash, only):
    jobs = [
        ("race", program(f"STRESS_ROUNDS=3000 {DIR}/racestress", "nothing went wrong", 1200), 0),
        ("alloc", program(f"for i in 1 2 3 4 5 6 7 8; do {DIR}/allocstress || exit 1; done; echo all-good",
                          "all-good", 900), 0),
        ("gosys", program(f"for i in 1 2 3 4 5; do {DIR}/pipego && {DIR}/procgo && {DIR}/manyfds -conns 18 && {DIR}/exitrace -spinners 8 -seed $i || exit 1; done; echo all-good",
                          "all-good", 600), 0),
        ("shell", shell_one, 0),
        ("files", files_one, 5),
        ("sftp", sftp_one, 0),
        ("bulk", lambda: bulk_one(kernel_hash), 2),
        ("logins", logins_one, 10),
        ("tcp", tcp_echo_one, 0), ("tcp", tcp_echo_one, 0), ("tcp", tcp_echo_one, 0),
    ]
    jobs = [j for j in jobs if only is None or j[0] in only]
    threads = [threading.Thread(target=looped, args=(run, n, f, p), daemon=True) for n, f, p in jobs]
    if only is None or "udp" in only:
        threads.append(threading.Thread(target=udp_echo, args=(run,), daemon=True))
    threads.append(threading.Thread(target=probe_logins, args=(run,), daemon=True))
    for t in threads:
        t.start()
    return threads


def main():
    ap = argparse.ArgumentParser(description="Load the running board from every side for hours; catch hangs.")
    ap.add_argument("--hours", type=float, default=1.0)
    ap.add_argument("--hang-after", type=float, default=60.0,
                    help="seconds with no ping and no SSH that make a hang (default 60)")
    ap.add_argument("--recover", action="store_true", help="power-cycle after a hang and carry on")
    ap.add_argument("--no-stage", action="store_true", help="the programs are already in /tmp/stress")
    ap.add_argument("--only", help="comma-separated workloads to run (default: all); "
                                   "race,alloc,gosys,shell,files,sftp,bulk,logins,tcp,udp,echo")
    ap.add_argument("-o", "--out", default="stress-run")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    held = board.take_the_board(0.0)
    run = Run(args.out, args.hours * 3600)
    started = time.time()
    if not args.no_stage:
        stage()
    ssh(f"mkdir -p {DIR}/files")
    rc, kernel = ssh("cat /boot/minikern.bin", timeout=300)
    kernel_hash = hashlib.sha256(kernel).hexdigest()
    time.sleep(10)
    mem_before = mem_free_kb()
    run.event(f"start: {args.hours} h, kernel sha256 {kernel_hash[:16]}, MemFree {mem_before // 1024} MiB")
    console = Console(run)
    console.start()
    pinger = Pinger(run)
    pinger.start()
    only = set(args.only.split(",")) if args.only else None
    if only is None or only & {"echo", "tcp", "udp"}:
        threading.Thread(target=echo_server, args=(run, args.hours * 3600), daemon=True).start()
        time.sleep(5)
    workers = start_workers(run, kernel_hash, only)
    threading.Thread(target=sample, args=(run, os.path.join(args.out, "stress.tsv")), daemon=True).start()
    threading.Thread(target=watchdog, args=(run, pinger, console, args.hang_after, args.recover, stage),
                     daemon=True).start()
    try:
        while run.going():
            time.sleep(5)
    except KeyboardInterrupt:
        run.event("stopped by hand")
    run.stop.set()
    for t in workers:
        t.join(timeout=1200)
    run.event("load stopped; settling 60 s")
    time.sleep(60)
    mem_after = mem_free_kb()
    open(os.path.join(args.out, "console.log"), "wb").write(console.log)
    ssh(f"rm -rf {DIR}/files {DIR}/sftp*")
    held.close()
    return report(run, pinger, console, mem_before, mem_after, started)


if __name__ == "__main__":
    sys.exit(main())
