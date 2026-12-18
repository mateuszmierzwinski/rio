# Stability campaign (2026-12-16 →)

Operator: "investigate issues with kernel stability and potentially network stack
stability, fix what is found, and do extensive tests of the OS on the VisionFive 2."

The board is reached only over Wi-Fi now (`docs/WIFI_BRIDGE.md`): console on
`192.168.86.29:2323`, power on the bridge's GPIO4 (`RAIL`), network pass-through at
100 Mbit. It boots QuokkaOS from NVMe; **there is no SD card**, so the suite's
`minikern.disk=sd` cases cannot run, and a netbooted kernel without `minikern.disk=`
would mount the NVMe root, which is the live system and the operator's data. Every
test boot here therefore either boots the installed system or passes
`minikern.nodisklog` and writes nothing to the NVMe.

## Plan

1. [x] Harness over the bridge: `board.py` console as `socket://` and the relay as the
   bridge's `RAIL`; the 8 KB replay drained before power-cycling (it holds the
   previous boot's "Hit any key", which would fire the autoboot catch early).
2. [x] Boot loop: N power-cycles of the installed system, each boot read for
   `KLOCK STUCK`, panics, traps, the DHCP time and SSH reachability.
3. [x] OS soak over SSH: ping latency over time, bulk SFTP both ways, process churn,
   file churn in a scratch directory; the kernel's own counters before/after.
4. [x] Investigate each failure to a cause, fix, and re-run the test that found it.

## Known before the campaign

| # | Symptom | Evidence | State |
|---|---|---|---|
| K1 | Boot hang ~4 s after DHCP | `KLOCK STUCK`: harts 1 and 2 wait, hart 3 holds; tag `0x3000002e` (resume thread 46), taken at `trap_handle+0x92` (`ffffffc00026bf82`). One of the first four boots of the 2026-12-16 dwmac build | **fixed** (two exit races; see log): 39/40 then final loop below |
| K2 | Network latency right after boot | pings 274–813 ms average for the first minute(s), while the bridge's own address answers in ~6 ms; settles to ~6 ms | **closed 2026-12-16: not the kernel, not the bridge.** The test workstation answered ARP on two interfaces, so replies went to its power-saving Wi-Fi card. Fixed on that host (`arp_ignore=1`, `arp_announce=2`): 6/6 boots fast; soak ping p95 16.7 ms |
| K3 | `cat` stops at 4–8 KB with EAGAIN | `cat /boot/minikern.bin \| wc -c` → 8192 and "Resource temporarily unavailable"; ssh exec delivers 4096; SFTP is whole | **fixed, board-verified** (blocking `write` returned EAGAIN) |
| K5 | Parallel SSH sessions fail to start programs | 8 sessions: `sh: … resource temporarily unavailable`, exit 126; console: `clone: every one of the 16 process slots is in use` | **fixed, board-verified** (`PROC_MAX` 16 → 64, threads 256 → 512): 16/16 sessions |
| K6 | A shell glob over ~200 files fails | `cat g*` → "Argument list too long" (E2BIG) | **fixed, board-verified** (`EXEC_MAX_ARGS` 32 → 4096): 200 files read back |
| K7 | sshd: `pipe2: too many open files` under 16 logins | 8/16 sessions; `FD_MAX` 64 per process, and the system-wide open-file pools sized by it too | **fixed** (`FD_MAX` 256, pools `FILES_MAX` 512; close-on-exec mask widened) |
| K8 | Concurrent logins dropped or reset | `TCP_MAX_CONNS` 16 for the whole system, listeners included; accept backlog 8 | **fixed** (64 connections, backlog 32): 30/32 concurrent logins, the 2 left are 20 s banner timeouts of 32 key exchanges at once |
| K9 | Go's `io.Copy` between two TCP connections moves 0 bytes | an echo server (`io.Copy(c, c)`) accepted connections and echoed nothing; `splice` (76) answered ENOSYS, and Go falls back to read/write only on EINVAL | **fixed, board-verified** (`splice`/`tee` answer EINVAL, Linux's "cannot splice these") |
| K10 | TCP over 127.0.0.1: ~2 s a round trip, truncated half-closed streams, then no connection opens | 28 round trips of 1 KB in 60 s; 15,492 of 32,768 bytes back; pairs stuck CLOSING/LAST_ACK trading ~450 segments/s until all 64 slots were full (`dial: i/o timeout`). Loopback delivers inside the sender's `tcp_emit`, and `tcp_flush` advanced `snd_nxt` and the state only after it: the peer's ACK arrived for "unsent" data and was dropped | **fixed, board-verified** (sequence and state move before the send, rolled back if it fails; retransmit timer set before the resend): 2,700–3,900 verified round trips per 30 s, 7 retransmits |
| K11 | A reader's end of file becomes "connection reset by peer" | 30 of 30 half-closed 32 KB rounds: the reader's window update reached a peer already finished and reclaimed, whose stack answered RST; `tcp_recv` reported the error before the FIN it had received | **fixed, board-verified** (no window update once the peer's FIN arrived; a received FIN is EOF before any later error — both as Linux) |
| K12 | `socket()` fails ENOMEM under connection churn | ~50 connections/s × 2 s of TIME_WAIT filled the 64-slot table with closed connections | **fixed, board-verified** (a full table recycles the ownerless TIME_WAIT slot nearest its end, as Linux's time-wait bucket overflow; `tcp_time_wait_recycled`) |
| K13 | Under load the board stops serving files: SSH, shells and programs all wait for ever | 3 min into the first `test/hil/stress.py` run: `KLOCK STUCK`, the holder a thread of a zombie (pid 203) last waiting on `root_own`; after the power-cycle, 52 s in, `RWLOCK STUCK: root_own readers 1 writer 0 writers_waiting 1`. An exit ended its siblings wherever they slept — abandoned off a hart, or leaving at their next wait — so a thread inside an XFS read (holding the root volume shared, or queued as a writer) never ran its release | **fixed** (holds counted per thread through the lock and device ports, `sched_hold`; a thread holding one is kept to finish and leaves at its next wait holding nothing, or on its way back to user mode; the exit waits for it (up to 60 s), else keeps the address space for the reap; `/proc/klock` `unbalanced_holds`) — load test below |
| K14 | Under SSH load sshd exits and every login in flight drops (`ssh` exit 255 at once) | `/var/log/sshd.log`: `accept tcp [::]:22: no space left on device`, `init: sshd exited 1; restarting in 1s`, four times in an hour; `/proc/net/stack` 238 resets to no socket. An epoll instance held 32 watches and a Go program has one instance for every descriptor, so the 33rd `epoll_ctl(ADD)` answered ENOSPC and Go returned it from `Accept` | **fixed, board-verified** (`EPOLL_WATCHED` = `FD_MAX`, scans to the instance's high-water mark); regression `src/userland/manyfds`: 16th connection refused on the old kernel, 28 connections (57 sockets) on the new |
| K15 | Under load the board hangs: `KLOCK STUCK`, the holder a zombie's thread | twice under the full load (3 and 5 min in): the holder a thread of an exited process, resumed into `on_user_return`. An exit ends its siblings and then lets the kernel lock go to wait for them; a sibling that was spinning for the lock at that moment ran the call it came in with — and a `clone` made a thread in the dying process that nothing marked or waited for, resumed later into the freed address space | **fixed** (an ended thread leaves at syscall entry, before the call runs, as Linux's pending fatal signal; `clone` refuses to make a thread in a dying process; `/proc/klock` `refused_dying_spawns`); `src/userland/exitrace` exercises it (the race needs every hart busy: 600 runs alone and 1,200 on four harts did not hit it). Judged by the load test below |
| K16 | Zombies whose parents died are never reaped | three `exitrace` zombies (0 threads) naming killed shells as parents, each holding one of 64 process slots; the kernel never gave an orphan to init | **fixed, board-verified** (on exit, children go to pid 1, which reaps with `wait4(-1)`; init woken if one is already a zombie; `/proc/klock` `orphans_given_to_init`) |
| K17 | Under load the board hangs: `KLOCK STUCK`, the holder the exiting process's own thread resumed into `sched_wait_on` | 4 min into a 3 h run on the K13–K16 kernel. The exit waits for its siblings by blocking 100 µs at a time, trusting the hart to idle (which releases the lock); when the deadline had passed before the scheduling loop looked, the thread was runnable at once, the hart never idled, and the sibling it waited for spun for the lock on another hart — neither moved. Waiting for kept siblings (K13), which need the lock to finish, made it common; the earlier hangs (K15) had the same holder shape | **fixed** (the wait lets the lock go explicitly each round — a ticket lock, so queued harts get in first; `/proc/klock` `sibling_lock_handovers`; a kept sibling is waited for up to 60 s so descriptors are never closed under it) — load test below |
| K18 | **The load hang, found**: `KLOCK STUCK`, the holder a zombie's thread, every 3–5 min under the full load | All four reports stopped at the same step — the hart's tag `0x3000_0000 + tid`, set just before the thread's address space is loaded, never followed by step 1: the hart loaded **freed tables**, its next fetch faulted and the fault path looped with the lock held. A guard at that step (`space_is_alive`) turned the hang into a line, and its provenance fields named the thread: `REFUSED tid 954 of zombie pid 137 … pid 137 exited by tid 954` — **the exiting thread itself**. `uspace_exit` frees the tables and then closes the descriptors, and a close can sleep in the filesystem (the last close of a deleted file removes it, taking the root's lock as a writer); resumed from that sleep, the thread was handed its own freed tables | **fixed** (the exiting thread runs on the kernel's table once its own are gone — it has only kernel work left; any other thread of a process with freed tables is refused and named; `/proc/klock` `kernel_table_resumes`, `dead_space_refusals`, `late_siblings`). K15's and K17's fixes are real hardening but were **not** this hang's cause |
| K19 | After an hour of load `socket()` fails ENOMEM again and connections time out | the K18 kernel's 3 h run, 22:36–22:45: `manyfds: socket: cannot allocate memory`; the table held FIN_WAIT_2 connections from the echo port to clients that had gone, and an ownerless FIN_WAIT_2 had no timer at all | **fixed** (an ownerless FIN_WAIT_2 is given up after 60 s, Linux's `tcp_fin_timeout`; `/proc/net/stack` `tcp_fin_wait_2_expired`; host test `an_orphan_fin_wait_2_is_given_up`) |
| K4 | Board stopped answering ~00:35 2026-12-13 | no ping, no ARP; recovered only by power | **closed as K1** (same symptoms; K1 fixed; no hang in 70+ boots since, 21 of them under a continuous console recording) |

## Log

### 2026-12-16

- **Harness over the bridge.** `board.py`: console as `socket://192.168.86.29:2323`
  (pyserial URL), relay `bridge:…:4242` (`SET RAIL HIGH` = off), the 8 KB replay
  drained before power-cycling; `uboot.py` through the same `open_console`. New
  `test/hil/bootloop.py`: N power-cycles of the installed system, each boot read for
  alarms and checked by ping + SSH. Smoke: 2/2.
- **K3 found and fixed (kernel).** `sys_read` waits on a blocking descriptor
  (2026-12-15) but `sys_write` and `sys_writev` returned the object's would-block as
  EAGAIN: a full 4 KiB pipe failed a blocking writer. Now `write_blocking()` waits on
  the poller key like a read (`wait_until_ready()`, shared); `writev` waits only
  before its first byte. Built; board check pending: `cat /boot/minikern.bin | wc -c`
  must say 786945, and `ssh root@board 'cat /boot/minikern.bin'` must deliver it whole.
- **K1 instrumented.** The resumed thread never gives the lock back, and the report
  said only "resumed tid 46". Now: resume step tags `0x31…`/`0x32…` + tid (address
  space loaded / timer armed, switching in), `resumed_ra` recorded per hart before the
  switch, and `KLOCK STUCK` prints `holder: tid … resumed into … state … waited on …`
  (`klock_set_holder_detail`, filled by the scheduler).
- **Soak baseline (old kernel):** ping p95 22 ms; pipes FAIL (4096); 7/8 parallel sessions;
  files FAIL (0 lines); SFTP 10/10. **After K3/K5/K6:** pipes whole (791,041 B both ways),
  16/16 sessions, 500/500 programs, 200 files read back, SFTP 10/10, no console alarms.
- **K5 found:** the process table held 16 processes, zombies included; QuokkaOS at rest uses
  ~8. `PROC_MAX` 64 (a `struct uproc` measures 8,000 B, so 1 MB with `exec_scratch`) and
  `SCHED_MAX_THREADS` 512 (Go starts ~8 threads a process).
- **K6 found:** `execve` took at most 32 arguments (`EXEC_MAX_ARGS`) although the stack
  builder places 4,096 and the byte budget is 32 KB; now 4,096.
- **K2 measured, not yet explained.** `/proc/net/dwmac` (new): every frame arrives by
  interrupt (`by_poll 0`, `rx_resumed 0`) even when pings take 600–993 ms in the first two
  minutes after boot, so it is not a missed receive interrupt. Next suspect: the kernel
  lock held long while services start (exec reads 3–20 MB programs); `/proc/klock` (new)
  reports the worst hold and its caller.
- **K1 diagnosed and fixed.** Boot loop on the old kernel: 24/25 (one `KLOCK STUCK`). With
  the fuller report one hang said: holder in the user fault path at `page_in_from_swap`
  (tag `0x2012`), its thread **"resumed into `sched_sleep_until`"**, right after
  `exit: pid 5 …` and `uspace: 1 thread(s) still on a hart; keeping the address space`.
  Cause: `sched_end_siblings` (and `sched_exit_proc`) mark a sibling on a hart
  `THREAD_DYING` and poke it, but the sibling's own trap can win the race — a Go thread
  enters `nanosleep` or a futex wait, and `futex_wait_in`, `sched_sleep_until` and
  `sched_wait_on` all set `THREAD_BLOCKED` unconditionally, erasing the dying. Off its
  hart it no longer held up the exit, which freed the address space; when its sleep ended
  the scheduler resumed it into freed page tables with the kernel lock held. Fix: a
  `told_to_end` mark set where siblings are ended; `leave_if_told_to_end()` at the three
  blocking points switches the thread away for good (released by `let_go_of`), and the
  scheduler refuses to resume a marked thread. `/proc/klock` `exit_races_left` counts both.
- **K1, second race (fixed).** After the `told_to_end` fix, 39/40 boots passed; the one hang
  said: holder resumed tid 0x37 at **resume step 0** (stuck loading its address space), its
  process slot **empty (pid 0)**, the thread last waiting on `sibling_channel` — the
  *exiting* thread itself. `uspace_exit` sets `zombie` before waiting for siblings, and
  `wait4`/`waitid` reaped on `zombie` alone, so a parent could destroy the address space
  while the exiting thread was still blocked in that wait or still on its hart. Now a zombie
  is reapable only when **no thread of it remains in any state but free**
  (`sched_threads_of`, in `uspace_reapable_child`, `wait4` and `waitid`), and the last
  thread leaving its hart wakes the parent (`wake_the_reaper` in `let_go_of`) so a reap
  does not wait for the 1 s recheck. `exit_races_left` counted 3 races a boot and 412 under
  the soak — each one a hang before.
- **K2 measured to the end.** In order:
  1. **NVMe polled with the kernel lock held** (its PCIe INTx cannot be demultiplexed yet):
     I/O-queue commands now wait in `irqwait_poll()` with the lock let go and interrupts on
     (the device lock already serialised the I/O path for the interrupt mode). Worst hold
     269 → 186 ms; `unlocked_polls` ~18,500 a boot.
  2. **`execve` copied programs a byte at a time**: `load_segment` looped 4,096 times a page
     through a `volatile` pointer with a range test per byte. `fill_page_from_file()` copies
     each page's file span once, word-wide (`copy_to_frames`). Build stage 45–58 ms → 23–25
     ms; worst hold 196 → 55 ms (`/proc/klock` `worst_hold_syscall: 221`, trail
     `2020 30000011 31000011 32000011 2035`).
  3. **The next-deadline scan on every return to user** walked all 512 thread slots: 13.6 us
     a scan, ~2 scans a lock acquisition, **44 % of all lock-hold time**. A bitmap of slots
     that may sleep with a deadline (`note_deadline`, `soonest_in_word`) makes it 0.58 us;
     lock-hold time halved (4.45 → 2.31 s per 10 s), lock waits halved.
  4. **What is left is not the board's.** Pings still run at ~400 ms for the first 1.5–5
     minutes after a boot, then ~7 ms. During the slow phase every request reaches the
     board one frame per interrupt and every reply leaves at once (`tx_behind 0`: no send
     ever found the previous frame still pending), the replies reach the LAN in bursts held
     up to 1.2 s, and the bridge's own address (whose replies skip its wire→air queue)
     answers in ~7 ms throughout; on the gigabit switch the board answered at boot. So the
     replies wait in the bridge's Ethernet → Wi-Fi path (`ethbridge` `wire_rx` → uplink
     queue → `wifi_tx`). Open in `src/c/iot/ethbridge`: per-frame queue time and `wifi_tx`
     duration in `STATS`; reflashing needs the operator (IO0).
- **New instruments, all in `/proc`:** `/proc/net/dwmac` (frames by interrupt or poll,
  `tx_behind`, resumes, drops) and `/proc/klock` (worst hold, its caller, syscall and tag
  trail, waits, `exit_races_left`, `unlocked_polls`, deadline-scan cost). The `KLOCK STUCK`
  report now names the holder's thread, where it resumed, its state, what it waited on, its
  pid (and whether a zombie) and its last trap.
- **K7 found and fixed, with a trap in it.** `FD_MAX` was 64 per process and also sized the
  *system-wide* pools of open files (`diskfiles`, `writefiles`, `dirfiles`): the whole
  machine could hold 64 open regular files. Now `FD_MAX` 256 (per process) and `FILES_MAX`
  512 (the pools). **Raising `FD_MAX` alone broke sshd**: `fd_cloexec` was one `uint64_t`,
  and `1ull << 70` on RISC-V shifts mod 64, so descriptor 70's close-on-exec landed on
  descriptor 6 and execs closed and kept the wrong files. It is an array of words now.
- **K8 found and fixed.** `TCP_MAX_CONNS` was 16 for the whole system (each slot ~65 KB of
  buffers) and the accept backlog 8: a burst of logins had SYNs dropped and sessions reset.
  Now 64 and 32 (`knet` 4.1 MB). Host tests (65) pass.
- **Harness lessons.** `bootloop.py` read the previous boot's late lines from the bridge's
  replay and stopped capturing early; it now judges only from this boot's `U-Boot SPL`
  on, and retries SSH up to 4 times, reporting the try. `nc` in a background job sees EOF on
  stdin and quits after the replay: use `nc --recv-only` (docs/WIFI_BRIDGE.md).
- **A harness bug of mine, recorded so it is not read as a board result.** Adding SSH
  retries to `bootloop.py` through `perl` turned `f"root@{BOARD_IP}"` into `f"root"` (Perl
  interpolated `@{BOARD_IP}`), so every round from then on "failed SSH 4 tries" against a
  host named `root`; the 30 minutes of console recorded during those rounds (21 boots)
  hold no kernel alarm. Fixed, and the loop now restores the power if it is stopped
  mid-round (a stopped run had left the rail HIGH and the board off).

### Final result (installed kernel sha256 `2a6669c9…`, kept as `minikern.bin.prev-20261216r`, 2026-12-16)

| Test | Before the campaign | Final kernel |
|---|---|---|
| Boot loop (power-cycle, alarms, ping, SSH) | 24/25 (K1 hang) | **30/30**, SSH on the first try every round, no alarm; plus 21 boots under a 30-minute console recording with no alarm |
| Worst kernel-lock hold | 269 ms | **44 ms** (`/proc/klock`) |
| Exit races (each a possible hang before) | — | handled: 2–3 a boot, 599 in one soak |
| Pipes (`cat \| wc`, SSH output) | 4,096 B of 791 KB | whole (795,137 B both ways) |
| Parallel SSH sessions | 7/8 | **16/16** (30/32 at 32, the rest banner timeouts of 32 key exchanges at once) |
| Programs started in a loop | 300/300 | 500/500 |
| Files (create, rename, read back, delete) | 200: glob refused (E2BIG) | 300: 45,150 lines read back |
| SFTP round trips, hash-checked | 10/10 | 20/20 |
| `execve` build stage | 45–58 ms (up to 290) | 23–25 ms |
| Ping, steady state | p50 5 ms | p50 4–8 ms, p95 ~20 ms |
| Ping, first 1.5–5 min after boot | ~400 ms (p95 628, max 1441) | **p95 16.7 ms, max 40.3 ms** from the first seconds after a power-cycle, once the pinging host's ARP flux was fixed (K2) |

Open: K2's bridge side (`src/c/iot/ethbridge`, needs a reflash at the board); K4 most likely
K1 but unproven. The board's `/boot` holds the campaign's kernels as `minikern.bin.prev-20261216a`…`q`.
- **K2: the board is cleared by its own registers.** 40 snapshots of `MAC_Debug`,
  `MTL_TxQ0_Debug` and both flow-control registers during a slow phase (pings at 421 ms):
  transmitter idle, transmit FIFO empty, flow control off — the board holds nothing after
  its DMA, and its replies carry ToS 0 like the bridge's own (the same Wi-Fi access
  class). The only path the slow replies take and the prompt ones do not is inside the
  ESP32: Ethernet receive → `wire_rx` → uplink queue → `wifi_tx`. **The fix is the
  bridge's**: an instrumented build is ready (`STATS` gains `uplink_max_wait_us`,
  `wifi_tx_max_us`, `uplink_slow`) and needs flashing at the bridge (IO0 + its USB-UART).
- **K2 traced per ping (2026-12-16, after the bridge got network updates).** The bridge's
  first update instruments both directions (`STATS`: `uplink_max_wait_us`, `wifi_tx_max_us`,
  `eth_tx_max_us`, `uplink_slow`). Over four power-cycles, no wired frame waited 100 ms in its
  uplink queue, even on the two slow boots (p95 541 and 679 ms, max 1.2 s). The bridge's second
  update keeps a ping trace (`TRACE`: request on the cable, reply off it, reply to the air).
  Across three more power-cycles the third was slow, and its 52 pings over 200 ms split as:
  **the board's turnaround ≤ 17.8 ms, the bridge ≤ 0.7 ms, everything outside them 200–1275 ms.**
  Neither minikern nor the bridge's forwarding holds the replies. The slow phase is the first
  ~60 s after a boot, on some boots only (3 of 7 here), and nothing differs on the board between
  a slow boot and a clean one (the same boot log, the XFS check done before the network starts).
  A concurrent ping from the router (.1) settles whether this workstation (PurpleEye IDS)
  or the Wi-Fi/access-point side adds it.
- **K2 found: the pinging host, not the board or the bridge.**
  - **Only the workstation's pings were slow.** On a slow boot, pinging from the workstation
    (.119) and from the router (.1) at the same time gave p95 668 ms from .119 and 17.6 ms from
    the router. The workstation's own pings to the bridge (same Wi-Fi, same MAC) stayed at
    13.7 ms.
  - **The workstation is on the /24 twice:** Wi-Fi `wlp4s0` (.80, `3e:30:e7:3d:86:f4`, power save
    on) and USB Ethernet `enp0s20f0u2` (.119, `d0:37:45:44:85:3d`). Linux's defaults
    (`arp_ignore=0`, `arp_announce=0`) make both answer ARP for .119.
  - **minikern's ARP is last-writer-wins** (`net_arp.c` `learn`), which is right, and Linux on the
    board would land in the same place. After a boot the board often holds .119 at the Wi-Fi
    MAC, so every reply to the workstation goes to a dozing Wi-Fi client, and the access point
    holds it until the client wakes: 0.5–1.6 s, in bursts.
  - **It clears when the workstation's own ARP over the cable rewrites the entry** (~1 min).
    Six power-cycles, six matches: the board's `/proc/net/arp` held .119 at the Wi-Fi MAC right
    after every slow boot (p95 536–845 ms), and at the Ethernet MAC 55 s later in five of them.
    Fast boots ended with the Ethernet MAC.
  - **Fix on the workstation:** `/etc/sysctl.d/90-arp-multihome.conf` with
    `net.ipv4.conf.all.arp_ignore = 1` and `arp_announce = 2`. Disabling the card's power save
    would only hide it.
  - **The kernel keeps no change for K2.** The bridge keeps its new counters and `TRACE`
    (`src/c/iot/ethbridge`), which is how the delay was placed outside both.
- **K2 closed (2026-12-16).** The operator set the sysctls on the workstation.
  - **Control:** six power-cycles. In all six the board held .119 at the Ethernet MAC from the
    start; ping p95 14–25 ms, worst 44 ms (the same six-cycle run before the fix: p95 536–845 ms).
  - **Soak straight after a power-cycle:** `ping PASS 600/600, p50 3.6 ms, p95 16.7 ms, max
    40.3 ms`. pipes 795,137 B ×3, sftp 10/10, procs 300/300 + 8/8 sessions, files 200
    (20,100 lines), ping after p95 17.4 ms, console 38.7 KB with no alarm.
  - **Every finding of this campaign is now closed:** K1, K3, K5–K8 fixed in the kernel; K2 on
    the test host; K4 as K1.

### Load test (2026-12-16/17): `test/hil/stress.py`

Operator: "do extensive stability testing, load that device and validate if it hangs."
`soak.py` checks one thing after another; `stress.py` runs every workload **at once** for hours —
`racestress` and `allocstress` looped, `pipego`/`procgo`/`manyfds`/`exitrace`, shell and file churn in
`/tmp/stress`, hash-checked SFTP and bulk SSH, bursts of six logins, `echostress` (TCP/UDP echo plus
loopback clients) hammered from the workstation — with a watchdog (no ping and no SSH for 60 s is a hang:
console tail kept, board power-cycled, run continues), console alarms, and a per-minute sample of memory,
load, `/proc/klock` and `/proc/net/stack`. `--only` runs a subset (how K14 was bisected).

| Kernel | Hangs | Notes |
|---|---|---|
| `5331ea9e` (start of the day's build) | — | the harness could not run: K9–K12 broke `echostress` before load |
| K9–K13 | 1 in 10 min | KLOCK STUCK (K18); sshd exits (K14) |
| K14–K17 | 1 every 3–5 min, three runs | each a zombie's thread on freed tables (K18) |
| guard + provenance | 0 (refused instead) | named the exiting thread itself → K18 |
| **K18 `eb244c25`** | **0 in 3.04 h** | board up the whole run (uptime 10,992 s); `kernel_table_resumes` 239 — each a hang before; `dead_space_refusals` 0, `late_siblings` 0, `unbalanced_holds` 0; worst lock hold 84 ms; ping 53,546/53,571 (p50 8 ms, p99 62 ms); MemFree drift 33 MiB |
| **K19 `7d87d3a9`** | **0 in 6.06 h** (overnight) | board up the whole run (uptime 21,845 s); `kernel_table_resumes` 377, `dead_space_refusals` 0, `late_siblings` 0, `unbalanced_holds` 0; worst lock hold 46 ms; ping 107,406/107,449 (p50 8 ms, p99 59 ms); MemFree drift 41 MiB, and 8,112 MiB free once settled (more than at the start: no leak); `tcp_fin_wait_2_expired` 63; the TCP table back to one connection after the load |
| final `745abe0b` (K19 + a tidy fix) | — | `soak.py` all PASS (ping p95 17 ms, pipes whole, SFTP 10/10, 300 programs, 8 sessions, 200 files); host tests 65/65; `clang_analyze` and `clang_tidy` clean (`cppcheck` not installed) |

Open after the K18 run — **service quality under overload, not hangs**:
- Logins take 10–50 s at load ~30 on four harts, and a 4-minute stall at 00:04 (root volume lock takes over 5 s,
  `RWLOCK STUCK` five times, recovered by itself): program starts queue behind XFS writers on `root_own`.
- UDP echo: 76 % not echoed under the full load (0 % with network load alone): not yet explained.
- 64 TCP slots are a capacity limit (6 % of host echo connections failed; K19's FIN_WAIT_2 timeout frees some).
