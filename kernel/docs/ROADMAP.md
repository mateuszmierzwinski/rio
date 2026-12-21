# ROADMAP — what is missing

What this kernel does **not** do yet. `FEATURES.md` is the other side: what
works today and what proves it. Sizes are estimates: **S** a day or less,
**M** a few days, **L** a week or more. Within a section, items are ordered by
what they unblock. **The board is the gate** (`bazel test //…:hil_test`); the
QEMU suite is repaired but sidelined. The full history of closed items is in
git, and the pitfalls are in `CLAUDE.md` §5.

---

## 0. Known defects

### Open

- [ ] **The board froze within minutes under exec-heavy load (2026-12-14/15)** — three causes found.
  **(0) Fixed, the trigger: `wait4` destroyed a `vfork` child's shared table — its parent's.** A child
  whose exec failed (Go's child exits 253; any pipeline into a command the board lacks) exited still
  sharing the parent's table; exit cleared `shares_pt` but left it `built`, and the reap then ran
  `uspace_destroy` on the parent's live tables (and, since (2), its frames). Every freeze of 2026-12-14
  followed `… | sed` or `sha256sum … | head` on a board without them, and the first one's log has
  `exit: pid 13 exited 253`. Exit now gives the claim up (`built = false`) and `uspace_destroy` refuses
  a shared table (`uspace_shared_destroys_refused`, 0 since); regression program
  `src/userland/vforkfail` (300 failed execs, then the parent's 8 MiB pattern re-read).
  **(1) Fixed: the frame allocator wrapped every frame 4 GiB or more above RAM's base.** `pmm_alloc`
  computed `base + (index << PMM_PAGE_SHIFT)` with a 32-bit `index`, so on the 8 GiB board any frame past
  +4 GiB came back 4 GiB lower: a single page as a page somebody else already held (silent corruption of
  whatever owned it), a 2 MiB block at +4 GiB as RAM's base — OpenSBI's PMP-protected frames. The
  zero-ahead hart (`uspace_zero_ahead`) then took a store access fault with the kernel lock about to be
  wanted back, and every other hart spun on it: no ping, no console. Reproduced 4 of 4 with
  `stress.sh` (SSH pipelines + SFTP 3 MB round trips) in 3.5 min on `059860c0` and on the source; the
  allocator's single-page hint walks forward through all of RAM, so any long enough exec-heavy load
  reaches +4 GiB — `76519070` has the same bug, only reached more slowly. The host test
  (`test_frames_above_four_gibibytes`) used a high *base* with small indexes and never shifted an index
  past 20 bits; `test_frame_indexes_past_four_gibibytes` does (fails on the old line). Kept as
  detectors: `mem: REFUSED a free` (a free reaching firmware, image or arena frames, with the caller) and
  `uspace: ZERO-AHEAD RECORD CORRUPT` (a zeroing step outside RAM or on kept frames) — the latter named
  the bad block (`40000000`). Very likely also the 2026-12-13 entry below and a candidate for the XFS
  damage repaired on 2026-12-14 (a page with two owners carries one's bytes into the other's writes).
  **(2) Fixed, the main cause: process exit never gave back a process's memory.** `pgtable_destroy`
  frees only table pages; nothing freed the frames they mapped, so every exit leaked all of it (~20 MB a
  short Go command). `cpuwhy` (now with free frames and heap traffic) showed free memory falling 65,000
  pages per 10 s with the heap flat; the freeze came as free reached ~1 %. `uspace_destroy` now walks
  every leaf (`free_every_frame`); kernel stacks leaked four pages a thread the same way
  (`stack_for_slot` reuses the slot's). After both: 2 × 20 min of `stress.sh` (1,788 and 1,940
  commands, ~5,000 processes each), free frames flat, no hang; `oomgo` (`src/userland/oomgo`) takes
  7+ GiB, dies with a fault, and every frame comes back within 10 s. The old image `76519070` also
  faulted on its own (kernel store access fault, 1 GiB-aligned address, 21 s after a boot) — the
  board runs the fixed image since 2026-12-15 03:30 (`c8b83598`; the old kept as
  `minikern.bin.old-76519070`).
  **(3) Open: memory exhaustion *during* load still freezes it.** `stress.sh` with `OOM=1` (`oomgo`
  every 45 s) froze 4 of 4: the holder sat in `wait4`'s reap at the remote fence `free_every_frame`
  then issued (breadcrumb `0x2005`, never `0x2008`), and with that fence removed (every `satp` switch
  already fences locally) in a load page fault. An SBI remote fence that never completes is the
  suspect — some hart not taking the firmware's IPI; `published_removal` now tags itself `0x2099`.
- [ ] **The board stops answering under sustained scan load (2026-12-13 ~00:35)** — *very likely causes (0)–(2) above (fixed 2026-12-15); confirm with a Binnacle scan once it runs again, then close.* — no ping, ARP dead, not self-recovering (unlike the sub-minute TCP stall). Needs a console capture of the next one; see `src/go/tools/binnacle/TASK.md`. Candidate ruled out for that boot: two NVMe commands in flight sharing the completion queue (fixed 2026-12-14, below) needs `minikern.nvmeirq`, and the boot ran polled (U-Boot's saved line, no `/boot/cmdline.txt` yet), so the driver held the kernel lock for every transfer. It remains a candidate for any boot with `minikern.nvmeirq`. **M**
- [ ] **Most metadata is written in place without being logged** — directories, free-space trees, extent forks and the inode b-trees reach the disk only in place; replay restores inode cores alone, and an older logged core can roll back later unlogged changes to the same inode. Since `xfs_log_checkpoint` a crash inside one operation is at least detected (dirty log → check → replay). Fix: log every dirty metadata buffer of an operation as buffer items (replay already applies Linux's), so replay restores whole operations. Also: with an external log, write-ahead on eviction covers only the log's own cache; `bcache_invalidate` keeps dirty buffers, so `xfs_log_replay`'s "drop every change" comment is false; §1 "dirty log → checked, mounted read-only" is stale. **M**
- [ ] **The SD card's `/init` is no longer the Go test binary — needs the operator** — `a stock Go binary off the card` fails because `/init` on the card is a 9,760-byte C program that exits 42 (seen 2026-10-29); the kernel ran it correctly. Needed: put the Go test binary (`src/userland/gotest`) back as `/init` on the card's ROOT, or say which `/init` the card should carry and the case will follow it. **2026-10-30:** `/init` on the card is now QuokkaOS init (2,949,282 bytes; it ran and started qmcd and statsd), and **`/swapfile` is gone** (`swap: cannot use /swapfile (rc -2)`), so `swap and a file-backed mapping` and `part of a transparent huge page sent to swap and back` fail too. Needed as well: a 64 MiB non-sparse `/swapfile` on ROOT (`dd if=/dev/zero of=/mnt/swapfile bs=1M count=64`).

### Done

- [x] **FAT entered half-way through across a device wait; four XFS writers not durable (2026-12-14, Batch A, host build; not on the board yet)** — FAT volumes had no lock while the SD card's driver let the kernel lock go mid-transfer; FAT's core keeps its long-name buffer, directory entry and name units in module statics used by reads, so every FAT vfs operation, mount and flush now holds **one exclusive lock for all FAT volumes** (`kernel/fatmount.c`). Not host-tested at the FAT level (the wrappers are kernel-only); the primitive is (`rwlock_test`). `xfsmount_symlink`, `chmod`, `chown` and `utimes` now flush (a checkpoint) like every other writer. Brought under the 25-line rule while there: `cache_for`, `irqwait_wait`, `open_regular`, `add_dirent`, `fdobjects_seek`, `fdobjects_open_pipe` (`console_file_ioctl`, 27, one `switch`, and `open_for_writing`, 26, are within the tolerance).
- [x] **A filesystem operation interleaved with another across a device wait (2026-12-14, host; not on the board yet)** — closed by the volume lock (§3 L1). **What the evidence showed about the mechanism, which the Open entry had wrong:** on *one* volume the buffer cache's own lock (`bcache_set_lock`, held across every device read and write, no hand-off on release) already keeps a second operation out while the first waits for that volume's device — it waits at its first cache access, and the holder retakes the cache lock before it can run. A second operation gets in only when the first sleeps *without* that lock: behind a third party's device call on the same cache (a raw block-device read, swap), or on another cache (an external log, a realtime device). **Across volumes nothing kept it out**, and the core's scratch is module-static: an operation on another volume ran inside the first's device wait and overwrote its gathered directory block, extent map or log record. `xfs_lock_test` (two `mkfs.xfs` volumes, a mutex as the kernel lock released by the device while a read is held open): a directory read on volume a while b's is read in a loop comes out **corrupted with no lock (56 of b's reads inside it, in one run) and with a lock per volume (55)**, whole with the one lock the kernel now gives every XFS volume; `xfs_repair -n` clean on all three images afterwards. Also found and fixed on the way: `xfsmount_mkdir_p` wrote its prefix's terminator past a 160-byte stack array for a component starting beyond byte 160 (paths up to 255 were accepted), and `volumes_umount` freed a slot an operation that had already resolved it could still be using (it now waits for the exclusive lock and marks the volume unmounted).
- [x] **Storage paths entered twice across a wait that releases the kernel lock, and an NVMe flush that flushed nothing (2026-12-14)** — evidence from the board after the 2026-12-13 hang: group 4's AGF block (agbno 1) held a free-space b-tree block (`AB3B`) whose own `bb_blkno` is agbno 4's daddr, and the inode chunk at agbno 16400 held what looks like SQLite page data — writes at the right LBAs with other buffers' bytes. Code reading found three defects: (1) **NVMe**: `submit` waits with `irqwait_wait`, which lets the kernel lock go for the transfer, yet `describe_buffer` filled one static PRP list "because one command is in flight at a time" — a second multi-page command rewrote the list the controller was still reading, so the first wrote the second's pages; the static DSM range page likewise; and the completion loop took the entry at the head as its own, so two waiters could consume each other's completions (and step the head past an unposted one). (2) **bcache**: a second flush refilled the one `gather` buffer under a write the device had not read yet; a second miss chose the slot still being filled (not yet valid, not yet pinned), so two block numbers shared one buffer; and `dirty` was cleared *after* the write, losing a change made during it. (3) **NVMe Flush was a no-op**, so the XFS write-ahead order (`xfs_log_checkpoint` → `bcache_flush_range` → `dev->flush`) was not durable on a drive with a volatile write cache. Fixes: `drivers/nvme_io.c` (pure, host-built) holds the device's `irqwait_device` from building a command — PRP list, DSM range — until its completion is consumed (serialisation over per-command lists: the link, not submission, is the cost, and one holder keeps "my completion is at the head" true by construction); the completion is still checked against the command id (`nvme_completion_mismatches_count`, must stay 0). `struct bcache` has a lock (`bcache_set_lock` with `irqwait_device_port`; the root cache in `disk.c`, one per volume in `volumes.c`) over the slot table, victim choice and fill, the gather buffer and the write-ahead range; `dirty` is cleared before the device call and restored on failure. `nvme_flush` sends Flush (opcode 0, namespace 1) when Identify Controller byte 525 bit 0 (VWC) says a volatile cache is present (`nvme_flush_count`), nothing otherwise; the boot log says which. SD (`dwmmc`) was already serialised (`irqwait_device`, 2026-11-03) and its card cache is never enabled (documented in `dw_flush`); virtio-blk polls with the lock held (documented). Host: `nvme_io_test` (a fake queue holds the first command open until a second arrives: with the lock the second waits; the **control** without it finds the first's PRP list rewritten and two in flight; Flush with VWC on/off; split, DSM, completion ownership) and `bcache_concurrency_test` (two threads: two flushes on one gather buffer and two misses on one slot, each with an unlocked **control** that shows the corruption; a block changed during its own write stays dirty, single and run — both fail with the old clear-after order, checked by mutation). **How it relates to 2026-12-13: not shown.** The races need the kernel lock to drop during an NVMe transfer, which needs `minikern.nvmeirq`; that boot ran U-Boot's saved line (`console=sbi minikern.disk=nvme minikern.init=1`, `binnacle/deploy/minikern/README.md`; `/boot/cmdline.txt` did not exist yet), so NVMe was polled and the kernel lock serialised every path above it. The defect that *did* apply that night is (3): writes acknowledged from a volatile cache that was never flushed, then a power cut — a consumer drive without power-loss protection can come back with LBAs holding other writes' data, which fits the evidence, but whether this drive reports VWC is unknown until the new image prints it. A single-threaded XFS bug writing one buffer's bytes into another slot also fits and is not excluded. **Not on the board yet.**
- [x] **A power cut left a log that said "clean" (2026-12-13, the board's NVMe root damaged)** — `close_txn` (`xfs_logwrite.c`) appended an unmount record after every transaction, while the transaction's in-place blocks were still dirty in the buffer cache; after the board hung under Binnacle's scans and was power-cycled the log read clean, neither `xfs_check` nor replay ran, and the root mounted read-write with two unreadable inodes (134348929/930). Now a transaction leaves the log dirty, and only a checkpoint (`xfs_flush` → `xfs_log_checkpoint`) marks it clean: the log's dirty blocks first (`bcache_flush_range`, device flush), then the rest of the cache, then the unmount record, flushed. The log is the cache's **write-ahead range** (`bcache_set_write_ahead`), so an evicted in-place block also waits for the log. Records since the last checkpoint name the first of them as their tail, so replay starts there; the writer checkpoints before the head would reach that tail. `xfsmount_remount`, `fsync`/`sync` (`xfsmount_flush`) and `reboot` (restart/power-off) go through `xfs_flush`; `skip_unmount_record` now holds the unmount record back from a checkpoint. Host: `bcache_test` (range flush, write-ahead at flush and at eviction, a failed write-ahead holding the rest back), `xfs_write_test` step `commitcrash` on every image — only the log's blocks reach the image, the remount finds it dirty, checks, replays and sees the new size (10000), and `xfs_repair -n` is clean after the flush; control: the old order (unmount record straight after the commit) leaves a clean log and loses the change (9000). A second control (`dirtylog`) shows `xfs_repair -n` does fail on a log left dirty, so its silence after every run means the log was closed. All 52 host tests and `:cve` pass; `minikern_board` builds. **Not on the board yet**, and two limits remain: most metadata (directories, free-space trees) is written in place unlogged, so a crash mid-operation is caught by the dirty-log check rather than repaired by replay; and with an *external* log, eviction ordering covers only the log's own cache.
- [x] **Three more found by fssd under a netfs root (2026-11-03)** — (a) **an XFS volume under a vfs mount was shadowed**: with netfs at `/`, `/volumes/nvme0n1p1` was answered by the netfs server (an empty directory on the workstation) because the vfs table matched `/` and the volume table was never asked; `vfs_set_claim(volumes_xfs_claim)` now hands a path to a strictly longer XFS mount point (a tie at `/` stays netfs, which is what netroot means); host `vfs_test`. (b) **`xfsmount_stat` looked every path up on the root filesystem**, so a file on a second XFS volume could be listed but not opened for reading; it uses the owning volume. (c) **unlink of an open file could leave `.deleted-N` for good**: the silly-rename sleeps on netfs, and a last holder that closed meanwhile was released before it was marked an orphan; the hidden name is now removed at once when nobody holds it. Board: "§3: volumes …" reads a file on the NVMe; fssd under netroot lists and streams the NVMe's video (whole, `bytes=0-1023`, tail) and its end-to-end run passes three times in a row.
- [x] **Five defects found by fssd on the board (2026-11-03)** — (0) **XFS had no `rmdir`**: a directory on a local volume could not be removed at all (`xfs_unlink` refuses directories, rightly); `xfs_rmdir` removes an empty one — its blocks (a block directory keeps them when emptied), its entry, its inode and the parent's link its `..` held — ENOTEMPTY otherwise, EINVAL for `.`/`..`; host-judged by `xfs_repair -n` (writecheck step `rmdir`: short-form, nested with the full parent refused first, a block directory emptied of 300 entries); the path buffers in `xfsmount` (parent, mkdir, create, rename) went from 128 to 256 bytes with the syscall layer's. (1) `open(O_CREAT, mode)` ignored `mode`: every new file was 0666 less the umask, so a key file created 0600 came out world-readable; the mode is now applied (less the umask) to a newly created file. (2) `fchmod` (52) was missing, so Go's `File.Chmod` failed with ENOSYS; it now changes the descriptor's path, with `fchmodat`'s check. (3) `sendto` on an AF_INET UDP socket read the address into an uninitialised `struct sock_addr` (the IPv4 reader never cleared `v6`), so a datagram went down the IPv6 path whenever the stack held a nonzero byte there — ENETUNREACH for a peer on the link; the reader zeroes it and `sendto`/`sendmsg` start from zero. (4) `unlinkat` ignored `AT_REMOVEDIR`: a directory was removed (on netfs) or refused whatever was asked and a full one answered ENOTEMPTY, where Linux answers EISDIR — so `os.RemoveAll` (which recurses only on EISDIR) removed nothing; now EISDIR without the flag, ENOTDIR with it on a file, and with it `rmdir` (above). Board: "§3: volumes …" (0600 stays 0600, fchmod 0640, umask 022 gives 0644, RemoveAll of a tree, ENOTDIR) and "§5: IPv6 sockets …" (an AF_INET UDP echo on :7779).

- [x] **`sched_arm_timer` arming a past instant** — not a defect: the interrupt follows within 158 µs (board, `waitloop`: 243 such arms, 3 superseded). Reported every boot as `sched: N deadlines armed already past`.
- [x] **The sleeper hang** — the two-address bug: wakes named one alias, sleepers the other. Board: `waitloop` with four live sleeping children, 200 rounds of each `wait4` form, 0 kernel faults.
- [x] **Kernel objects had two addresses** — the kernel is now linked at `0xffffffc000200000` and runs only in the top half: `start.S` jumps high before any C runs, and secondaries do the same in assembly. A child's exit no longer wakes the parent's low alias. Step C is in §7.
- [x] **Kernel faults on the housekeeping beat** — harts no longer idle on a process's page table, and `uspace_destroy` takes the table off every hart first (`sched_forget_address_space`). This ended the `dwmac_poll`/`plic_claim`/`temp_jh7110_sample` faults.
- [x] **Forked children died** — `give_every_mapped_page` is on by default (`minikern.noforkleaves` is the control). On the board, waitloop's 400 rounds pass in about 7 s with 0 kernel faults.
- [x] **Filesystem image mounted from DRAM** — `minikern.disk=ram minikern.diskat=<addr>:<len>`. Images come from `test/hil/fixtures.py` (`mkfs.xfs`, gzipped, payload `0..255`) and are fetched by `board.py -i`.
- [x] **Board harness in the tree** — `test/hil/board.py` (one boot) and `suite.py` (cases) run as `hil_test`. Each run rebuilds and digest-checks the staged image, and all self-tests run in one boot.
- [x] **`MADV_DONTNEED`/`MADV_FREE` ignored** — `uspace_discard_range` now discards the pages, and the next touch reads zero. Proven on the board: `minikern.dontneed` exits 0, and the `minikern.keepadvice` control exits 200.
- [x] **User-memory corruption under Go** — the cause was the ignored `MADV_DONTNEED`. On the board, 5,000 clean rounds with the fix, while the `minikern.keepadvice` control fails by round 9.
- [x] **Embedded program's stack unrecorded** — the raw program path now records its 64 stack pages, so `mmap` no longer places a mapping on the live stack. `uspace_stale_records` reports the next case.
- [x] **`sched_end_siblings` left threads running** — a busy sibling now gets an aimed interrupt, `sched_yield_now` no longer resurrects ended threads, and the caller blocks until siblings leave. Proven on the board with `minikern.endsib=1`.
- [x] **Kernel register set entering user mode** — interrupts are now off between arming `sscratch` and `sret` in `uspace_enter_frame`. `trap_mismatched_entries` checks the invariant.
- [x] **Detectors reported before any program ran** — the detector counters are now printed after each program finishes, not at the end of hart startup.
- [x] **Idle hart never told the process had ended** — harts are poked when a process ends, and the wait in `uspace_run` reports which harts have not left.
- [x] **Poke to the boot hart never delivered** — the boot hart now enables software interrupts. `trap_software_interrupts` counts pokes taken against pokes sent.

---

## 1. Process model

### Open


### Done
- [x] **A death by signal reported as one** — `wait4` gave a child killed by SIGSEGV as `WIFEXITED` with code 245 (the stored −11's low byte), and `waitid` said `CLD_EXITED`: a shell or Go's `os/exec` could not tell a crash from an exit. Now `WTERMSIG` / `CLD_KILLED` with the signal; `exit` keeps its code's low byte (`exit(-1)` is 255, never a "signal"), and an unhandled user fault is recorded as SIGSEGV rather than `-EFAULT`. Board: the sigframe case reads its children's SIGSEGVs through `wait4`; "§P2: wait4 …" and QuokkaOS's `rc` unchanged.

- [x] **Process-wide pending signals** — `kill` raises on the process's pending set, and the thread woken is one with the signal unblocked; a thread that unblocks it later takes it. It used to go to the first thread, so a program whose main thread blocks a signal never received it. Board: `§1: a signal to the process is taken by a thread that can take it` (15).
- [x] **`nanosleep` interrupted, `clock_nanosleep`, `CLOCK_REALTIME`** — an interrupted sleep returned 0 after sleeping short, and now returns `EINTR` with `rem`. `clock_nanosleep` (relative and `TIMER_ABSTIME`) was missing. `CLOCK_REALTIME` returned time since boot, not the date. Board: `§1: nanosleep interrupted…` (255); hostile cases for `getresuid` and `clock_nanosleep`.

- [x] **Saved ids and unprivileged `setuid`** — `setresuid`/`getresuid` (syscalls 147/148, both missing) and a saved uid. Capabilities follow Linux's rule: cleared for good when all three ids are non-zero, only the effective set when the effective uid leaves 0, restored from the permitted set when it returns. An unprivileged `setuid` may move to its real or saved uid. Board: `§1: saved ids` (127), `process model self-tests`, `hostile syscall arguments`.

- [x] **QuokkaOS init on the board** — three runlevels up, a dying service restarted, `rc list` answered every round (the `quokka:` suite case).
- [x] **`execve` started programs one instruction late** — `execve` was missing from `syscall_steps_over_ecall`'s exceptions; proven by `minikern.execone` and `/bin/tiny` on the board.
- [x] **`execve` dropped address-space fields; concurrent `execve`s shared one scratch** — exec adopts a whole seeded scratch, one per process slot. Proven by QuokkaOS init starting services in parallel.
- [x] **`wait4` after `fork`** — `EFAULT` on copy-on-write pages fixed (`uspace_break_cow` shared by the fault and copy-out paths); both `wait4(pid)` and `wait4(-1)` proven on the blocking path, `waitloop` 400 rounds on the board.
- [x] **`fork` with copy-on-write** — uses refcounted frames, a COW bit in the PTE software bits and a COW fault handler. Proven on the board by `src/userland/forktest`; `minikern.wait=1` proves `wait4` reaps the child.
- [x] **Process groups and sessions** — adds `setpgid`/`getpgid`/`setsid`/`getsid`, `kill` (pid, group, 0), and `SIGSTOP`/`SIGCONT` as a `THREAD_STOPPED` state. Proven on the board with `minikern.pgrp=1`, which exits 7.
- [x] **Controlling terminal** — canonical mode, echo, `^C`/`^Z`/`^D`, `TIOCG/SWINSZ`, `TIOCG/SPGRP` and `SIGTTIN`. The line discipline is host-tested (`core/tty.c`, `test/tty_test.c`), and the board passed a real typed-line test.
- [x] **`SIGTSTP` from the keyboard** — one `uspace_deliver_signal` now stops processes on `SIGTSTP`/`TTIN`/`TTOU`, and the one-second `nanosleep` clamp is gone. Proven on the board by the `runtype.py` `^Z` test: 7 with the key, 174 without.
- [x] **Users and groups** — adds real and effective uid/gid, `setuid`/`setgid` (both ids), and XFS ownership. The permission check (`core/access.c`) is host-tested and called from `openat`. Proven on the board with `minikern.uid=1`.
- [x] **Resource limits** — `prlimit64` gets and sets limits under POSIX privilege rules. `RLIMIT_NOFILE` and `RLIMIT_NPROC` (per uid) are enforced. Proven on the board with `minikern.rlimit=1`.
- [x] **`getpid`/`gettid` returned 1** — both now return the real pid and tid, so Go's `tgkill` preemption reaches the right thread. Proven on the board: the pgrp test passes as the third program in a boot.

---

## 2. Memory

### Open

- **A mapped file is held whole, once per open** (2026-12-19, B3). `mmap` reads the file into the kernel's heap, up to
  64 MiB, and each faulted page is then a copy: five programs using `libstdc++.so` (22 MiB unstripped) hold it five times,
  before their own pages. Good enough for the first Mesa runs with stripped libraries; LLVM will not fit. It is also what a
  program's start costs (measured 2026-12-20): 274 ms for that library and 149 for Mesa's driver, each time, as nothing of it is
  kept (`refs/minikern/2026-12-20-speed.txt`). What it needs:
  file pages read on demand and shared (a fault that may sleep on the disk, a page cache keyed by inode and offset).


- [x] **`pgtable_map` could write through a borrowed kernel table** — since step C a process borrows only the kernel's top half, and its own mappings are all below `USER_TOP`, so no walk for a user address reaches a kernel table. The boot counter stays (`pgtable: no process wrote into the kernel's tables`).
- [x] **ELF segments are in the region record** — `load_segment` records each segment (`record_segment`); a page two segments share gets the union of their rights in the earlier region, as its mapping does. The `wait4` case that hung at round one under the old layout passes its 200 rounds.

### Done

- [x] **Cutting a file mapping: one file reference per piece** — a partial `mprotect` cut a file region into pieces sharing one reference, and each piece gave it back when it went: the file was freed under the regions still reading it. Now each new half takes its own (`vma_set_split_hook`), and partial `munmap` of a file mapping, which was refused for want of this, works. Host: `vma_test`. Board: `§2: a file mapped in 2 MiB pages` (63).

- [x] **Transparent huge pages** (operator priority 2026-10-28) — an ordinary anonymous private region gets a 2 MiB page on first touch of an aligned window it covers whole and nothing has touched (Linux's `always`; `minikern.nothp` turns it off). Discard, unmap, `MAP_FIXED`, `mprotect`, `mremap`, `fork` and swap split a megapage they cover only in part (`split_huge`: same frames, same rights), so no byte a program reads can change. A first version allocated and zeroed 2 MiB before asking whether the window was free: Go's stress ran 15× slower. Now `pgtable_megapage_free` is asked first, and the run takes the same 33 s as with THP off. Board: `§2: transparent huge pages…` (127, 7 huge, 5 split), the `nothp` control, the 2,500-round §0 reproducer.
- [x] **Huge file mappings** — a private file mapping's window, 2 MiB aligned in address and file and wholly inside the file, gets one megapage filled from the file. Board: `§2: a file mapped in 2 MiB pages` (15; 2 from a file).
- [x] **Huge pages in swap** — swap-out splits a megapage and sends out only the page chosen; the other 511 stay. Board: `§2: part of a transparent huge page sent to swap and back` (1 out, 1 back in).
- [x] **`mprotect` of part of a huge page** — re-mapped 4 KiB over the 2 MiB leaf, which dropped the other 511 pages' contents. This affected `MAP_HUGETLB` too. Now a megapage covered whole is changed in place, and one covered in part is split, or refused (`EINVAL`) in a `MAP_HUGETLB` region.

- [x] **`fence.i` after loading code** — issued after segments are loaded, behind a data fence; board-verified on exec.
- [x] **Leaf walker read swapped-out PTEs as addresses** — `pgtable_for_each_leaf` requires `PTE_V` itself.

- [x] **Demand paging** — pages are backed on first touch from the `vma.c` region record, and the user-pointer validator backs pages too. On the board, 1,396 pages were demand-backed in a Go run.
- [x] **Copy-on-write** — done for anonymous memory. Private file mappings need no COW because each page is filled privately, and `MAP_SHARED` is refused.
- [x] **File-backed mappings** — `MAP_PRIVATE` read-only mappings over a regular-file `openat` (16 MiB cap). The region holds a reference to its file. Proven on the board: `minikern.filemap=1 minikern.disk=sd` exits 63.
- [x] **`mremap`** — shrinks, grows in place, or moves without copying (`MREMAP_MAYMOVE`/`FIXED`). `MREMAP_DONTUNMAP` is refused. Proven on the board: `minikern.mremap=1` exits 63, with 4 pages moved and none newly backed.
- [x] **`munmap` never cleared the region record** — record removal and page dropping are now separate steps, and `munmap` does both. This closes a use-after-free that silently returned zero pages.
- [x] **Swap** — a swapfile set up with root-only `swapon`/`swapoff`, swappiness in the flags, `MADV_PAGEOUT`, a free-page watermark and a clock victim policy using `PTE_A` (A-bit faults are handled in software). Proven on the board with a 64 MiB `/swapfile`.
- [x] **Huge pages for user space** — `MAP_HUGETLB` gives 2 MiB pages with aligned placement (`vma_find_free`) and falls back to 4 KiB. A partial unmap is refused, and `fork` copies blocks the parent has touched. Proven on the board: `minikern.huge=1` exits 127.
- [x] **`mmap` flags** — every flag is now honoured (`MAP_POPULATE`/`LOCKED`/`FIXED_NOREPLACE`), vacuous (`NORESERVE`, `STACK`, …) or refused (`SHARED`, `GROWSDOWN`). The wrapping bound in the fixed path is fixed. Proven on the board: `minikern.mapflags=1` exits 127.

---

## 3. Filesystem and VFS

### Open

- [ ] **A write moves the file's mtime and ctime** (S, found 2026-12-15) — `xfs_file_write` takes no time:
  XFS stamps times on create, link, rename and `utimensat` only, so a file written through a descriptor that
  stays open (every service log) keeps its creation date, even with the clock set at boot. Linux stamps both on
  every write that changes data. Host step in `xfs_writecheck` first: a write then `xfs_repair -n`, the time
  read back.

**XFS is complete only with formatting, recovery and defragmentation (operator, 2026-12-14).** Recovery means
repair, not only log replay: a filesystem this kernel cannot read must be made readable by this kernel, on the
board, with no Linux and no disk taken out. Every step is host-judged the way the writer is: real `mkfs.xfs`
images, damaged on purpose, repaired by our code through `xfs_writecheck`, then `xfs_repair -n` must find
nothing. Design: repair lives in `src/core/xfs/xfs_repair*.c` (one pass a file; beside the rest of the library
rather than in a `repair/` subdirectory, because the `:xfs` target globs `src/core/xfs/*.c`) on the existing
b-tree engine; it runs at mount when the superblock carries `NEEDSREPAIR` (refused except to a mount made with
`repair_mount`), which the kernel itself sets when it meets corruption at run time (an inode that is not one, a
b-tree block that fails its checksum) — so a damaged root is repaired on the next boot instead of being mounted
as it is. Entry point `xfs_repair(fs, opts, report)` (`xfs.h`), `check_only` writes nothing; **the core allocates
nothing**: the per-inode table (~3 bytes an inode + 8 a chunk, a few MiB for the board's root) is carved from an
arena the caller passes, `KERR_NOMEM` + `arena_needed` when too small. v5 only (v4 refused).

- [~] **R1. `NEEDSREPAIR` is set on corruption met at run time** — done for the inode reader: every way an
  inode fails its checks (not an inode, wrong number/version, checksum, UUID, impossible fork) now sets the
  incompat flag in the primary superblock, writes that block through at once (`bcache_flush_range`), and the
  read answers `EUCLEAN` (`KERR_UCLEAN`, 117) — not on a read-only mount, not while a repair runs. The next
  normal mount refuses; `repair_mount` takes it. Host: `xfs_test` `corruption_is_flagged_for_repair` (and the
  read-only control), `xfs_write_test` every `repair*` damage step (flag absent before the read, on the image
  after, normal mount refused). **Left:** a failed block checksum and a b-tree that does not hold together are
  still plain `EIO` without the flag. **S**
- [x] **R2. Repair phase 1: headers** — checked: every group's AGF (stamp, number, length — the last group's
  short one —, the four tree roots and heights, free-list ring position, free counts), AGI (stamp, number,
  length, both inode-tree roots, counts, unlinked heads), AGFL (stamp, number, every listed block inside the
  group) and secondary superblock (stamp, geometry). Any fault stops the repair before anything is written
  (`KERR_NOTSUP`, named). Host: `xfs_test` `repair_refuses_what_it_cannot_do` (no headers: refused, disk
  byte-identical); `repairclean` on every image. **The fuzzer** (`fuzz_xfs` now runs a check-only repair and a
  repair after its walk; 837,014 inputs, 10 min, 0 crashers after the fix) found the pass walking every group of a
  superblock that claimed 4,294,967,295 of them — the mount checks only that the groups cover the filesystem:
  the group count must now match the size and the pass stops at the first faulty group; pinned in
  the corpus as a crafted input of that shape (`testdata/fuzz/…/FuzzXfs/888d96913b6c8e1d`, replayed by `:cve`). **Since R5 (2026-12-14)** a
  damaged AGF, AGI or AGFL — or a tree that does not walk (all six are walked now) — no longer stops the repair: the
  group is recorded as damaged (at most 8; every group damaged is refused as a misreading) and rebuilt, and the pass
  goes on through every group so check-only reports everything in one run. **Each fault is named field by field**
  (`AGF magic` / `AGF checksum` / `AGF UUID` / group number / length / each tree's root / free list / counts) and the
  damaged sector is printed — first 64 bytes in hex and what they look like (`xfs_repair_diag.c`: all zeroes, all
  ones, another XFS structure by name, an SQLite header, text, or other data); bad inodes the same. A secondary
  superblock is still only checked: damaged, it refuses (`bootrepair`). **S**
- [x] **R3. Repair phase 2: inodes** — every chunk the inode b-trees hold (`xfs_btree_each`: heights, counts and
  sibling cycles checked), sparse holes skipped; an allocated inode that fails `xfs_dinode_verify` (magic,
  version, number, checksum, UUID) or `xfs_dinode_shape_fault` (type, fork format for the type, attribute fork
  offset, inline size, extent count and range, b-tree root) is cleared: every reverse-map record it owns —
  data, attribute and fork b-tree blocks — collected in one walk and given back (`xfs_free_owned`, or
  `xfs_free_data` on reflink so a shared block is only unshared), then freed in both inode trees and the
  counter and rewritten as a free inode. A free inode that is not one is rewritten. Refusals: no reverse map
  (the blocks cannot be found — `minimal` image), a bad root, more than 1,024 bad inodes. Host: `xfs_write_test`
  `repairbadinode` (a ~50-extent file with a fork b-tree cleared, its neighbour intact), `repairtwo` (two
  adjacent inodes, as on the board), `repairclean` after every writer step on every image (0 found), all
  `xfs_repair -n` clean. The block→owner map of every good inode belongs to R5, which is what needs it. **M**
- [x] **R4. Repair phase 3: directories and link counts** — every sound directory in the inode table is listed
  (no tree walk, so no recursion and a cut-off subtree is still seen); an entry naming a bad, cleared, free or
  impossible inode is removed; a directory's count is made 2 + its subdirectories; an inode nothing names (not
  the root, quota/realtime files, or an unlinked-but-open one) is linked into `/lost+found` (made 0700 when
  absent) as its number, a directory's `..` re-pointed (shortform header or block-form entry) and the parent's
  count raised; files' counts made their number of names. A cleared directory's blocks are found by owner in
  the reverse map and read for their entries (`XDB3`/`XDD3`, owner checked) — the evidence of what it held;
  its children reach `/lost+found` as unnamed inodes, which also covers a shortform directory whose entries died
  with its inode. Refused (orphans and counts left) when a directory cannot be listed. Host: `repairbaddir` —
  **the board's case**: `/var/lib/binnacle` (4 MiB database in many extents, its journal files, 40 small
  files, a subdirectory) with its inode overwritten `81 c7 …`: cleared, `/var/lib` no longer names it and
  `mkdir` works again, 44 entries salvaged, every file in `/lost+found/<ino>` byte-identical, the subdirectory
  re-parented; `repairbadsfdir` (the shortform variant); every repair followed by a check-only repair that must
  find nothing. **Left (R5):** `..` of directories not moved is not verified, nor a directory named twice. **M**
- [~] **R5. Repair phase 4: space trees rebuilt** — **done for a damaged group (2026-12-14), the board's case**: a
  group whose AGF, AGI or AGFL fails, or one of whose six trees does not walk, is rebuilt whole before the inode
  passes run. *Evidence* (`xfs_repair_evidence.c`, `xfs_repair_groupscan.c`): chunks from the inode tree when the
  AGI holds, otherwise from **one sequential scan of the group** (256 KiB device reads; an inode block is one holding
  an inode that is itself — magic, v3, its own number, CRC, UUID), an inode in use when it has a mode or, when it is
  not an inode any more, when some reverse map (any group's) still names it; a chunk with nothing in use dropped;
  the reverse map from the AGF's root, otherwise from the same scan — a node found there tried as the **lost root**
  (the highest that walks whole, then the most records), otherwise the leaves alone, where an owner whose records
  disagree is given up, not guessed; no block at all: the map is lost and a dead inode there is said to be unfound.
  *Owners* (`xfs_repair_owners.c`): the headers (`OWN_FS`), log, chunks (holes left out), **every sound inode's**
  data, attribute and fork-tree blocks in the group (any group's inode), and the bad inodes' evidence — dropped
  where it overlaps what a sound inode says (with reflink, only a sound file's data may be shared); sound owners that
  clash refuse; merged per owner by the checker's rule. *Rebuild* (`xfs_repair_rebuild.c`): free space = the gaps;
  reference counts = where data owners overlap; all trees laid bottom-up (`xfs_btree_build`, even levels, no
  non-root block under half full) into one run cut from the end of the largest free extent, with the free list
  beside them (filled to the writer's depth, as much as fits); AGF, AGI (a sound AGI's unlinked lists kept), AGFL
  written whole; every group planned before any is written; superblock counters recounted. The bad inodes stay
  credited with their blocks in the new map, so R3/R4 then run as on an intact group: a dead database is recovered
  from the **found** root's records. Check-only runs all of it short of writing and changes no byte. The writer's
  free-list refill now takes several runs when a nearly full group has no single one (`xfs_agfl.c`). Host
  (`xfs_write_test`, every image, `board` included): `repairagf` (AGF garbage in the directory's group, and in the
  group a file of another group spills into: two groups rebuilt, every file byte-identical), `repairagi` (chunks
  found by scanning), `repairagboth` (**the board's likely state**: AGF + AGI + AGFL + the by-block root + a
  directory and its multi-extent database, adjacent inodes, all `81 c7 …`: the root found by scanning, the
  database recovered byte-identical from 67 salvaged records, 43 names salvaged), `repairagrmap` (the same with
  every reverse-map block of the group garbage: rebuilt, the two dead inodes reported unfound, nothing invented,
  the 43 survivors in `/lost+found`); each: check-only reports and leaves the image hash, the repair, a normal
  mount, a second check-only finds nothing, `xfs_repair -n` clean. `xfs_write_test` 54/54 host tests green
  (1,512 s); `fuzz_xfs` (which runs a check-only repair and a repair) 300 s, 179,076 inputs, 0 findings. **Left:** only damaged groups are rebuilt (a
  sound group's trees are trusted as walked — `xfs_btree_each` checks the leftmost path and the leaf chain, not
  every node); log zeroed clean; AGI unlinked lists walked (a damaged AGI's are emptied); realtime extents of a
  cleared realtime file; quota charges of cleared inodes; a secondary superblock rebuilt; a damaged group with no
  single free run for its trees is refused (the trees are laid in one run); a sparse chunk whose
  inode block is wholly overwritten reads as a hole. **L**
- [x] **R6. Repair at boot** (host-proven; **not yet run on the board**) — every XFS volume a boot mounts (the
  root, and the root disk's other volumes) goes through `xfs_boot_mount` (`xfs_repair_boot.c`, wired by
  `kernel/xfsboot.c`): mounted with `repair_mount`, then by `minikern.xfs_repair` — absent: a volume flagged
  `NEEDSREPAIR` is repaired and mounted again normally; `=1`: every volume repaired; `=check`: a check-only
  repair, nothing written, a flagged volume mounted read-only (and says so); `=off`: never, a flagged volume
  read-only. A repair that refuses leaves the volume read-only with the reason; v4 is mounted as it is. The
  arena comes from `kzalloc` (16 MiB first; `KERR_NOMEM` retried at the size the repair asked, plus 4 MiB, up to
  three times — nothing is written before the arena is known to be large enough). The report: one line per
  bad inode (what it owns in the reverse map, what becomes of it), every name a dead directory held (up to
  200), every entry removed, every orphan with its kind and size, every link count fixed, every recovered
  file, then the totals; it lands in `/var/log/kernel.0.log` (klog now keeps 256 KiB, so the lines before
  the mount are still there) and, after any check or repair, in `/boot/xfsrepair.log` — the root may be
  read-only then. **Options from `/boot/cmdline.txt`** (`core/bootopts.c`): read after the boot partition
  is mounted and before any XFS volume (`volumes_automount_boot`/`_rest`), one line of printable ASCII up to
  512 bytes, only `minikern.` options, the firmware's keys win; anything else refused whole with a log line.
  Host: `bootopts_test` (hostile files: no newline, NUL, control bytes, UTF-8, two lines, overlong, other
  options, duplicates, a key too long, room exactly enough and one short), `fuzz_bootopts` (1.3 M inputs, 0
  findings; corpus `FuzzBootopts`, replayed by `:cve`), `xfs_write_test` step `bootrepair` (off and check
  leave a flagged image byte-identical and read-only; check on an unflagged damaged one stays writable; a
  damaged secondary superblock makes the repair refuse — read-only, still flagged; the default repairs with
  an arena too small at first; a forced repair of a sound volume changes nothing). **S**
- [x] **R3/R4 addition: a bad regular file is recovered, not freed** (`xfs_repair_plan.c`,
  `xfs_repair_recover.c`). A bad inode's core is garbage, so its type is read from its blocks: the first
  written data block the reverse map gives it is a directory block naming it as owner (`XDB3`/`XDD3`/`XDF3`,
  leaf, node) → salvaged as before, blocks freed; anything else — ambiguity included — → its data is
  recovered: `/lost+found/<ino>.recovered` (mode 0600; `.2`… when the name is taken) is given exactly the
  data extents the map lists, at their offsets (holes stay holes, unwritten stays unwritten, records cut at
  the 21-bit extent length), size = end of the last written block (**rounded up to whole blocks**: the true
  size died with the inode), the records moved to the new owner (`xfs_rmap_map_shared` for a block another
  file shares, which keeps its count and gets `REFLINK`), fork b-tree and attribute blocks freed. It runs
  last, after the directories and links passes, so the dead inode's number is not reused while the map still
  credits it; a checkpoint follows each file. A file whose records overlap or need more than 65,536 extents
  refuses the repair before anything is written. Check-only lists, per bad inode, its data and fork extents
  and blocks and what it would do. Host (`xfs_write_test`, every image with a reverse map incl. `board`):
  `repairdbdir` — **the board's case**: `/var/lib/binnacle2` and its 4 MiB − 1,234-byte multi-extent
  `binnacle.db` both overwritten (adjacent numbers when run alone, as 929/930); the database comes back
  byte-identical, sized 4 MiB, the 43 other entries salvaged; `repairsparse` — a file with two holes,
  shared with a reflink clone, recovered with its holes and its share; `repairflag`, `repairbadinode`,
  `repairtwo` now expect their files recovered. Found on the way: **`xfs_create`/`xfs_mkdir` of a name
  that exists leaked an inode** (allocated and written before the directory refused the name; `xfs_repair`
  saw it disconnected) — the name is now looked up first.
- [ ] **F1. Formatting on the board** — `mkfs` as a kernel operation behind a userland command (`mkfs.xfs`'s
  defaults: v5, reverse map, reflink, sparse inodes, `nrext64`; label, log size), judged by `xfs_repair -n` and by
  Linux mounting it. **M**
- [ ] **D1. Defragmentation** — `xfs_fsr`'s method: a file's extents copied into one freshly allocated run, then
  the forks exchanged in one logged transaction; a userland command walks a tree. Judged by extent counts
  before/after and `xfs_repair -n`. **M**

**Live repair (operator, 2026-12-14): check and fix a mounted root while the system runs, as Windows' chkdsk
does — a run-time corruption must not take the board down to read-only.** In order:

- [x] **L1. One lock per XFS volume (2026-12-14, host; not on the board yet)** — a sleeping reader/writer lock
  (`core/rwlock.c`: a waiting writer closes the door to new readers, so a long check or a stream of reads
  cannot starve one), installed per volume (`xfs_set_lock`, kept across `xfs_mount`'s reset) and taken at
  every entry: all of `kernel/xfsmount.c`'s public functions (`enter_volume`/`leave_volume`, shared to read,
  exclusive to write, flush, trim or read attributes), the mounts (`xfsboot_mount`, `xfsboot_mount_plain`)
  and `volumes_umount` (exclusive; it marks the volume unmounted so a thread that resolved it earlier and
  waited finds it gone). **One lock for every volume, not one each**: the core's scratch (`fs->dirblock`,
  the extent-map array, the log record, the attribute fork buffers) is module-static, so two volumes'
  operations interleave in it — `xfs_lock_test` shows a directory read on one volume corrupted by reads of
  another with no lock *and* with a lock per volume, whole with the one lock. A volume whose directory
  blocks span several filesystem blocks takes even its reads exclusive (they gather into `fs->dirblock`).
  **R1 from a reader**: under a shared hold the `NEEDSREPAIR` write is left pending and made by `xfs_leave`
  after taking the lock exclusive and re-checking (`xfs_lock_test`, control: written at once). Detector:
  `xfs_unlocked_entries` (inode reads and flushes on a locked volume without the lock), must stay 0, printed
  at boot and by every `XFSCHECK`. Host: `rwlock_test` (readers together, a writer alone, a writer waiting
  for a reader, a waiting writer holding back a new reader — the last fails with the door removed),
  `xfs_lock_test` (above; `xfs_repair -n` clean after), `bcache_concurrency_test` (two readers missing on
  one block share one fill; control: cached twice). **M**
- [x] **L2. Live check (2026-12-14, host; not on the board yet)** — `xfs_check_live`
  (`xfs_repair_boot.c`): the boot check's own run (`run_repair`, the same arena retries) over a mounted
  volume, under the volume lock **shared** — readers go on, writers wait — after a checkpoint and with the
  cache's clean copies dropped, so it reads the device and nothing dirty can appear; one check at a time
  (`KERR_BUSY`). Kernel interface: `XFSCHECK` (`_IOR('X', 240, …)`, minikern's own) on a directory
  descriptor, `CAP_SYS_ADMIN` like `FITRIM` beside it, a 288-byte report — an `ioctl`, not a `/proc` read,
  because a read that starts minutes of locked work would run for every `grep -r /proc`. Command:
  `userland/quokkaos/cmd/xfscheck` (`-volume DIR`; exit 0 clean, 1 damaged, 2 unfinished, 3 not run), in
  `binnacle/deploy/minikern/make_root.sh` as `/sbin/xfscheck`. Host: `xfs_writecheck` runs every check-only
  pass through both paths (19 on the board-shaped image: every R1–R5 damage step, the post-repair second
  looks, `repairclean`) and after both boot-check mounts of `bootrepair` compares the live report with the
  boot's own (`xfs_boot_mount.last`) — field for field, image unchanged; `xfs_lock_test` runs a check while a
  reader reads inside it, a writer waits and a later reader waits behind the writer. Board case written
  (`xfscheck.elf`: a sound root found clean, a report in kernel memory `EFAULT`, non-root `EPERM`) and not
  run. **M**
- [ ] **L3. Live repair** — the same passes writing, one group or inode at a time, through the log; the bcache
  flushed and its stale copies of rebuilt blocks dropped. **Data stays served during a fix (operator,
  2026-12-14):** the volume lock is held shared, not exclusive; only the affected group or inode is locked
  against writes (read-only), the rest of the volume stays writable. A replacement structure is built in free
  blocks beside the damaged one while readers keep using what is there, then swapped in by one logged commit
  (the AGF/AGI root or the inode's fork pointer) under that object's exclusive lock for the moment of the swap
  only; the old blocks are freed after. Reads of an object whose damage makes it unreadable answer `EUCLEAN`
  until its swap. **L**
  - *L3 prerequisites, Batch A (2026-12-14, host; not on the board yet):* **built** — the core's scratch is
    per volume (`struct xfs_scratch`: directory gather and hash pairs, extent map and tree blocks, the reflink
    copy, attribute buffers, the log record, the replay's record, item and bookkeeping, the log check's
    sector, the repair walk; `xfs_set_scratch`, ~3.4 MiB a mounted volume, kept for the slot), so each volume
    has its **own** rwlock (`xfsboot_give_own`); `xfs_lock_test`'s cross-volume case now passes with a lock per
    volume (89–91 of b's reads run *beside* a's, a whole) where that arrangement corrupted a before — kept as
    the control on one shared scratch. **Group and inode locks** (`xfs_objlock.c`): reader/writer stripes
    (group g → g mod 64, inode i → i mod 256) under the volume lock, order volume → group stripes ascending →
    inode stripes ascending; an out-of-order take, a take without the volume lock, or an upgrade is refused
    (`KERR_DEADLK`) and counted (`xfs_lock_order_violations`, must stay 0, printed with
    `xfs_unlocked_entries`). Host: two writers in two groups under a shared volume run together, two in one
    group do not, every refusal counted (mutants that drop the order test or the volume-lock test fail it).
    **Not used by any writer yet, and why — every writer path stays volume-exclusive:** each changes state
    the whole volume shares — the superblock's free counts (`fdblocks`/`icount`/`ifree`), the log's head and
    record, the quota records — and the allocator may leave the group it was asked for
    (`xfs_alloc_somewhere`), so no writer can name its groups before it starts. Listed: create, mkdir,
    symlink, link, unlink, rmdir, rename, write (grow, fill, CoW), truncate, attributes set/remove, chmod,
    chown, utimes, trim, flush/checkpoint, mount, replay, repair. Splitting them needs a log lock (one
    transaction appends at a time), per-group free counts summed lazily, and an allocator that locks its
    group before searching — the work a live repair's "a writer to another group proceeds" needs first.
  - *B1, live repair with the volume shared (2026-12-14, host; not on the board yet):* `xfs_repair_live`
    (`xfs_repair_boot.c`, shared runner with the live check): the boot repair's run under the volume lock
    **shared** — every read is served, writers wait — `NEEDSREPAIR` on the disk from the first write to the
    last as at boot, so a repair cut short is finished by the next boot. Each directory or inode it changes is
    locked exclusive for that change (`xfs_rp_hold`: the dead names of one directory in one hold, `..` fixes,
    link counts, `/lost+found`'s mkdir, entries and recovered files), and readers take a directory shared
    to list or look it up (`xfs_dir_list`, `xfs_dir_lookup`) under a shared volume hold; the repair's own
    lookups read through its hold (`rwlock_mine`: the lock records its owner through the sleep port's
    `who` — `sched_current_tid` in the kernel, `irqwait_set_identity`). A damaged group's headers and trees
    (R5) are rebuilt without an object lock: no read path reads them and every writer is out — **not** "built
    beside and swapped by one logged commit": they are rewritten in place as at boot, and the directory
    changes are in-place writes, not logged (the §0 "most metadata is written in place" defect); readers
    are kept from half-states by the locks, a power cut by `NEEDSREPAIR`. Interface: `XFSREPAIR`
    (`_IOR('X', 241, …)`, `CAP_SYS_ADMIN`), `xfscheck -repair`. Host: `xfs_write_test` runs the board image's
    13 repair steps a second time with every repair live (`boardlive`, `XFS_WRITECHECK_LIVE`; 12 live
    repairs, each step's own expectations, `xfs_repair -n` clean, a wait with one thread fails the run);
    `xfs_lock_test --repair`: two damaged files in a 300-name directory, a reader of an unaffected file reads
    inside the repair, a writer arriving during it waits and completes after, a lister of the directory never
    sees it half-way (19 listings: before, after), the report exact (2 bad, 2 entries), a live check after
    finds nothing, `xfs_repair -n` clean. **Its control does not fail**: with the repair-side lock removed the
    host run still shows no half-way listing — the removals' blocks stay cached between them, so no device
    wait opens a window — so what is proven is the exclusion itself (`xfs_lock_test` case 4, mutation-
    checked), not that the window occurs. Board case (`xfscheck.elf`): `XFSREPAIR` refusals only (kernel
    memory `EFAULT` before any work, non-root `EPERM`); no repair runs on the board's data. **Writers to other
    groups still wait** (B2).
  - *B2, writers in disjoint groups at once (2026-12-14): not built — nothing in it is safe alone.* Every
    one of these must land before any writer can drop from volume-exclusive to volume-shared + its group
    and inode locks; each without the others makes nothing concurrent, so none was merged half-way:
    1. **Per-operation scratch.** `struct xfs_scratch` is per volume, not per operation: two writers on one
       volume would share the extent map (`fork_map`, `fork_blocks`), the reflink copy, the log record, the
       directory gather buffer and the attribute buffers. Needs a small pool of scratch sets per volume (each
       ~3.4 MiB, so 2–4 per volume), taken with the group lock and named in `struct xfs_held`.
    2. **The log under its own short lock.** `log_head`/`log_cycle`/`log_open`, the record being built and
       `xfs_log_checkpoint` are one volume's; a transaction must build and append its record holding a log
       lock (ranked above every inode stripe, or taken with nothing else held), and a checkpoint must wait for
       open transactions — today a checkpoint writes the whole cache, which another writer is still changing.
    3. **Superblock counts as per-group deltas.** `fdblocks`/`icount`/`ifree` in block 0 change on every
       allocation; each group's AGF/AGI already counts its own, so the superblock's can be summed lazily
       (Linux's lazy counters, `xfs_recount_summary` exists) instead of written by every writer.
    4. **An allocator that stays in its group.** `xfs_alloc_somewhere` moves to another group when one is
       full (`alloc_other_group`), so a writer cannot name its groups first: it must take the next group's lock
       in ascending order (refused by the order checker if it holds a higher one — then drop everything and
       restart with the larger set), and the inode allocator likewise.
    5. **Quota records** (`xfs_quota.c`) are one file per kind, charged by every writer: a quota lock, or
       per-group charges folded at commit.
    6. **Proof:** a writecheck step pair running two writers in two groups under the object locks, judged by
       `xfs_repair -n`, and a control (both in one group) that the locks serialise.
    Until then the live repair's writers wait (B1), as listed under Batch A above.
- [ ] **L4. In-use objects deferred** — an inode a process has open (or a cwd/mapping) is not rewritten under
  it: it is reported and left NEEDSREPAIR for the boot repair, as chkdsk schedules `/f` for a restart. **M**
  - *Design (2026-12-14, not started):* the in-use set is taken **before** the repair takes the volume lock —
    a port the kernel fills (`xfs_repair_opts.in_use`, sorted inode numbers) from every open descriptor's
    path (disk, write and directory files), every process's cwd and every file-backed mapping, resolved to
    inode numbers; resolving them under the repair's own shared hold would re-enter the lock behind a waiting
    writer and deadlock. A snapshot is sound for bad inodes: one that is already corrupt cannot be newly
    opened or entered (its read answers `EUCLEAN`). A bad inode in the set is **not** marked bad: its entry,
    blocks and number stay, it is reported (`deferred` in the report and `XFSCHECK`'s), and the repair ends
    with `NEEDSREPAIR` still set so the next boot finishes it. If a deferred inode's group is also damaged
    (R5), the rebuild would read its garbage fork as a sound owner — so that repair is refused whole, with the
    reason, and left to the boot. Test: a writecheck step that holds one of two bad files "open" through the
    port: one cleared, one deferred, the flag still on the disk, the boot repair then clears it.
- [ ] **L5. Repair on detection** — EUCLEAN at run time schedules L3 for the damaged group/inode instead of only
  setting NEEDSREPAIR and going read-only. **M**
  - *Design (2026-12-14, not started; after L4, which keeps it from rewriting what a process holds):* not a
    kernel worker — the repair needs an arena of megabytes and minutes of a thread, and the scheduler starts
    only user-process threads, from a trap frame (`sched_spawn*`): there is no kernel thread to give it. **A deferred job in user space**: R1 already flags the volume and
    leaves it writable; the kernel adds a read-only `/proc/xfsrepair` listing each mounted XFS volume whose
    `needs_repair` is set (reading it starts nothing), and a QuokkaOS service runs `xfscheck -watch 30s`,
    which repairs (`XFSREPAIR`) each volume it lists. The volume stays writable apart from the damaged objects,
    which answer `EUCLEAN` until the repair. Test: host — the R1 path sets the bit the file reports; Go — the
    watcher repairs each listed volume once per appearance, with a fake kernel.


- [~] **Realtime files on the board — needs the operator** — truncate, holes and unwritten extents in realtime files are built and host-judged (`xfs_repair -n -r`, extent sizes 4 and 16 KiB). A board run needs a second block device for the realtime subvolume; the board has the operator's NVMe and one SD card.

### Done

- [x] **Storage for a file server (fssd, 2026-11-03)** — `/proc/volumes` lists every volume on every attached disk (`name fstype label uuid bytes mountpoint flags`, Linux names `mmcblk1p2`/`nvme0n1p1`, probed once at attach by `core/volinfo`); disks other than the root's are presented but **not** mounted at boot; `mount("/dev/<name>", "/volumes/<dir>", type|"auto", MS_RDONLY)` mounts one (read-only behind a device that refuses writes), `umount2` flushes and unmounts, `EBUSY` while a descriptor holds a path under it (`fdobjects_open_under`), table slots and caches reused; XFS volumes appear in `/proc/mounts`; **read descriptors are lazy**: a read-only open keeps the path and reads where asked (`xfsmount_read_path_at`, the read-write descriptors' reader), reads are live, a file of any size opens (16 MiB was the limit), and the whole file is loaded only when `mmap` asks for it (the fault path cannot sleep), up to 16 MiB as before; `fstat` never loads; a file unlinked while a reader has it is silly-renamed like a writer's; paths up to 256 bytes (were 128). Host: `volinfo_test`. Board: "§3: volumes …" — the NVMe's XFS mounted read-only (never written), listed, EBUSY then unmounted and remounted, every refusal, a 20 MiB file streamed with its digest, a 177-byte path.

- [x] **An extent map of any height** — `xfs_fork.c` loads a tree of up to five levels and stores the least-height tree whose root fits the inode, each level filled evenly; the map holds 65,536 extents (was 4,096, and two levels: ~5,000 with 512-byte inodes). Host: `xfs_write_test` `tallfork` (7,000 extents → root level 2, cut to 900 → 1, to 5 → in the inode) on every image, `xfs_repair -n` clean. Board 2026-11-01: `/w_tall` in `fswrite` — 7,000 extents, root level 2, read back, removed — on the v5, `mkfs.xfs`-defaults and v4 RAM-disk cases.
- [x] **A log Linux left dirty is replayed** (was "needs the operator": a Linux-written dirty log is now made without root, by the host's own kernel under QEMU — `scripts/make_linux_log.sh`, fixture `test/testdata/linux_dirty_log.img.xz`). The replay reads items of any number of regions, operations split across records, and applies inode items with their forks (inline, extents, b-tree roots converted from the in-core layout, device numbers), buffer items with their checksums recomputed by block type (Linux logs buffers unsealed) and an inode buffer's unlinked pointers only, buffer cancellations, inode creates, dquots, and extent-free intents left unfinished; any other intent without its done item refuses the replay. The superblock's lazy counters are recounted and its quota fields re-read after a replay. Five older bugs found by the fixture: **transaction operations were stamped `LOG`, which Linux's recovery skips** — a log this kernel left dirty would have been ignored by Linux; the logged-core conversion lost the 64-bit extent count and swapped big timestamps' halves; the dquot version was taken to be 3 (it is 1), so every Linux quota record was refused; quota records were placed end to end (they are packed per block) and read through the file size (Linux leaves it 0); and the quota fields were taken from before the replay, so nothing was charged on a filesystem Linux had put quotas on. Host: `xfs_linuxlog_test` (replay, the files as the log left them, a write over the result, `xfs_repair -n` clean), `xfs_write_test` `efi` (an unfinished free finished, a finished one not repeated; `xfs_logprint` reads the items as EFI/EFD). Board: "§3: a log Linux left dirty is replayed" — 3 transactions, 247 items, and the file Linux truncated reads at its new size. **The fuzzer then found** that the superblock's log fields were shift counts before they were checked (§9).
- [x] **Inodes whose fork is past the inode's 412-byte cache** — read, not refused: `xfs_inode_fork` hands a reader the cached copy, or the inode's own block with that block's format and extent count (a caller's older copy of the inode with fresh bytes cut off the newest extent); the extent and b-tree lookups, inline file data, shortform listing and the shortform-to-block conversion use it, attribute buffers cover any literal area, and the writer's cache guards are gone. Host: `xfs_write_test` runs every step on 1 KiB and 2 KiB inodes, and `bigfork` reads and grows an 848-byte shortform directory — `xfs_repair -n` clean. Board: "§3: the write path on 1024-byte inodes" — `/big`'s 848-byte fork read, every `fswrite` step on 1 KiB inodes; its attribute-leaf step needed 80 fillers, not 12, because a 1 KiB inode now keeps a whole fork.
- [x] **Attributes past one leaf block** — an attribute fork in node format, read and written (`xfs_attrnode.c`): a full leaf is compacted, then split, and the fork's one leaf becomes a node index at block 0, on the da-tree shared with directories (`xfs_danode.c`, now behind a port: each owner supplies its block I/O); the fork's extent map becomes a b-tree past the inode (`xfs_fork.c` serves either fork); the last attribute removed leaves an empty shortform fork; a remote value's blocks are given back when its attribute goes. Fixed on the way: removing a remote attribute zeroed the leaf's `usedbytes`. Host: `xfs_write_test` `manyattrs` — 1,500 attributes, every tenth 3,000 bytes, node fork in a b-tree, listed and read, half kept for `xfs_repair` to judge, a second file emptied — on every image. Board 2026-11-01: `fswrite` sets 600 attributes on one file (node format — no single leaf holds them), lists them, reads a sample across a remount and removes them all, on the v5, `mkfs.xfs`-defaults and v4 cases.
- [x] **Directories of any size** — the node directory's hash index is a da-b-tree of any height (`xfs_danode.c`: path descent, node splits up to a root that grows a level in place, keys kept equal to each child's highest hash, emptied nodes removed), and the free index a run of free blocks (each describing 2,016 data blocks, an emptied one given back). Was: one node (~177,000 names) and one free block (~338,000). Removal finds its data block through the hash index (2.7 → ~0.3 ms a name at 300,000). Host: `xfs_write_test` `bigdir` — 200,000 40-byte names, root level 2, a second free block, every other name removed and both halves looked up, the rest removed — `xfs_repair -n` clean; 600,000 names checked by hand. Board 2026-11-01: the rewritten node path in the v5, `mkfs.xfs`-defaults and v4 `fswrite` cases (1,200 names, 5 leaf splits) and the 8 KiB-directory-block case; the multi-level index itself is host-proven only.
- [x] **A split leaf's index update used a stale inode** — `split_leaf` added the new leaf to the fork and then updated the index through the caller's copy of the inode; once the directory's fork was a b-tree that a store rebalances, the copy named the wrong block and a create at 108,698 names answered `ENOENT`, half-made. The inode is re-read after the fork changes.
- [x] **A full free list refused frees** — a truncate of ~900 scattered extents merged reverse-map blocks onto the group's free list until `xfs_agfl_ensure` answered `NOSPC` for the next free; the list is now drained back to free space (`drain`, raw free and raw unmap, as Linux's `xfs_alloc_fix_freelist`). Host: `xfs_write_test` (defaults image, every step then `tallfork`) failed before, passes after, `xfs_repair -n` clean.
- [x] **A VFS layer, `mount`/`umount2`, overlay** — `core/vfs.c` port and longest-prefix mount table (FAT, netfs, overlay); `mount("netfs")` under `CAP_SYS_ADMIN`; overlay with copy-up and whiteouts. Board 2026-10-29 (`overlaygo`, FAT `/boot` cases).
- [x] **`/proc`, `/sys`, `/dev` as filesystems** — `kernel/synthfs.c` (stat, listing, read; writes `EPERM`) over `procfiles.c`: `/proc/self/{maps,status,comm}`, `stat`, `uptime`, `loadavg`, `cpuinfo`, `mounts`, `version`, THP and CPU files under `/sys`. Board `procgo` (re-run 2026-11-01).
- [x] **`/proc` depth** — per-hart `cpuN`, `ctxt`, `btime`, `processes`, `procs_running`; user/system split from trap stamps; `/proc/<pid>/`. Board `procgo`, `cpugo`.
- [x] **`/proc/ps/`** — `by-pid/`, `by-user/`, `by-name/`, one value per file. Board `procgo`, `namego`.
- [x] **Device nodes by path** — `/dev/null`, `zero`, `urandom`, `random`, `console`, `tty`; stat as character devices, list in `/dev`. Board `procgo`.
- [x] **`ioctl` and raw terminal mode** — `FIOCLEX`/`FIONCLEX`/`FIONBIO`/`FIONREAD`, termios with canonical and raw modes (`VMIN`/`VTIME`); an unhonoured bit is refused whole. Board `ioctlgo` (re-run 2026-11-01), `rawgo`.
- [x] **`ppoll` and `pselect6`** — over each object's readiness, sigmask kept until a handler runs. Board `pollgo` (re-run 2026-11-01).
- [x] **`.` and `..` resolved against the tree** — `core/pathres.c`, one component at a time, links expanded first, `ELOOP` at 40. Host `pathres_test`; board `dotgo`.
- [x] **Timestamps, `UTIME_OMIT`, `ftruncate`, unlinked-while-open files** — `stat`/`statx` report times (bigtime honoured at all 30 sites), a removed file a writer holds is renamed aside until the last close. Board `timesgo`, `unlinkgo`.
- [x] **The writer's speed** — `xfs_write_test` ~4½ min → 48 s (slice-by-8 CRC32C; gprof).
- [x] **`chmod` over netfs** — `OP_CHMOD` in the protocol, netfsd sets permission bits through `os.Root` and refuses setuid/setgid/sticky (`EPERM`, not dropped); the kernel's `vfs_ops.chmod`. Host: `service_test`, `fsadapter_test` (escape refused); board `netfsgo` 2026-11-01: 0600 and 0644 round-trip through `stat`, setuid refused with `EPERM`.

- [x] **Directory and file syscalls** — `getdents64`, `fstat`, `newfstatat`, `statx` (honest `stx_mask`), `statfs`, `faccessat`, `mkdirat`, `unlinkat`, `renameat2`, `linkat`, `symlinkat`, `readlinkat`, `fchmodat`, `fchownat`, `utimensat`, `lseek`, `fsync`/`fdatasync`, `openat` create/truncate; board-proven.
- [x] **`truncate`/`ftruncate`, `umask`, `chdir`/`getcwd`** — free-block accounting asserted on the board; `umask` read by create (`0022`→`0644`); relative paths resolve in `copy_in_path`; all inherited across fork/exec.
- [x] **B-tree format forks** — keyed descent in `xfs_bmbt.c` behind `xfs_bmap`, every disk number checked; board: 3,000- and 40,000-entry directories list completely, payload checksums exact.
- [x] **Directory hash index** — `xfs_dirhash.c` name hash, leaf binary search and node descent with collision runs; board requires `0 walked` lookups.
- [x] **B-tree board case** — the expectation was wrong, not the reader; the case asserts `cat: hash index answered`.
- [x] **8 KiB directory blocks** — passes on the board (2026-10-31: `/p2999`, 12 hashed, 0 walked, checksum exact). Not a reader bug: the reader at `9edc86b7` reads the same `mkfs.xfs -n size=8192` image on the host (3,000 files); the board failures predate the single-address kernel.
- [x] **Multi-block directories** — leaf/node directories with several data blocks are read and written (dirblocks).
- [x] **Dirty filesystem checked, mounted read-only** — `xfs_check` validates group headers, b-tree roots, counts and root inode, writing nothing; board-proven with a log this kernel left dirty.
- [x] **Log replay** — all-or-nothing replay of inode and buffer items in the block cache, host-byte-order inode conversion; board: dirty log replayed, pre-crash file intact, writable, with read-only control.
- [x] **Automount by label** — `ROOT` at `/`, others at `/volumes/<label>`, virtual `/volumes`, longest-prefix resolution, one `struct xfs` per device; board-proven on a two-volume GPT image.
- [x] **The root is found by its `ROOT` label** — on any partition of any attached device (NVMe before SD), not partition 1; FAT boot partitions are skipped. Board: FAT p1 + ROOT p2, from a RAM image and from the real card.
- [x] **Extended attributes** — shortform, leaf (with free map), remote values and b-tree attribute forks (host-tested); namespaces as flags; board: 14 attrs across a remount.
- [x] **Directory growth through every shape** — shortform → block → leaf → node, multiple data blocks, leaf splits, `bests`/free blocks maintained; board: 400 names added/found/removed twice.
- [x] **Inode chunk and multi-group allocation** — new contiguous inode chunks (`xfs_alloc_extent` smallest fit), `xfs_alloc_somewhere` across allocation groups; board-proven with counters and a `single_group` control.
- [x] **XFS format coverage** — v4 and v5 read/write (real `mkfs.xfs -m crc=0` image), `mkfs.xfs` defaults read **and written** (sparse inodes, `nrext64`, exchange-range, parent pointers, reverse map, reflink), inode sizes 256–2048; board-proven.
- [x] **Writes on a filesystem made with `mkfs.xfs` defaults** — The reverse map is kept on every allocation and free (`xfs_rmap.c` over a full B+tree with split, borrow, merge and root collapse, `xfs_btree.c`; blocks from a refilled AGFL). Judged by `xfs_repair -n` in `xfs_write_test`: minimal, defaults-without-rmap and defaults images, 1,800 files in and 1,700 out (rmap tree 1 → 2 → 1 levels), clean, with a control that fails when the map is not kept. Board: `§3: the write path on a filesystem made with mkfs.xfs defaults`.
- [x] **Writer bugs `xfs_repair` found once it was the judge** — None of these was visible to the hand-built fixtures:
  - inode chunks not aligned to `sb_inoalignmt`;
  - v5 `blkno` never stamped on directory and remote-attribute blocks;
  - `bestfree` never updated, and free spans never joined;
  - the attribute extent count (`di_anextents`) never written;
  - the data extent count written to the wrong field under `nrext64`;
  - the remote-attribute header laid out wrong;
  - attribute entry sizes rounded to 8 instead of 4;
  - every directory entry typed as a regular file;
  - sparse inode records written as a 32-bit count;
  - a free block's owner over its UUID, and its `nused` miscounted;
  - node keys stale after a removal;
  - a first remote attribute failing `ENOENT`;
  - file growth mapping blocks at `di_nblocks` instead of the written offset;
  - unlink freeing b-tree forks, realtime blocks and attribute blocks wrongly or not at all.
- [x] **Every XFS b-tree written at any height** — free space (both trees), inodes and free inodes, reverse map and reference counts on one engine (`xfs_btree.c`), blocks from a refilled free list or the allocator. A chunk Linux filled — absent from the free-inode tree — can have inodes freed again. Host: 1,200 free extents in a group, 17,000 inodes, two-level trees in and out; `xfs_repair` clean.
- [x] **Extent maps that outgrow the inode** — files and directories become b-tree forks (`xfs_fork.c`); host: a 1,024-extent file and a 2,400-name directory, written, truncated, removed.
- [x] **Writes into holes, unwritten extents and shared blocks** — a hole gets a zeroed block, an unwritten block is zeroed and written, a reflinked block is copied first (`xfs_fill.c`); frees of shared extents lower the counts (`xfs_reflink.c`). `xfs_reflink_clone` (`FICLONE`'s semantics) exists, used by the host test.
- [x] **The log is a ring** — records go at the head, in its cycle, padded to the log's stripe unit, wrapping with the cycle; replay runs from the tail. It used to write at block 0 in cycle 1, which a log Linux had wrapped reads as dirty. Host: a log taken round past its end (cycle 1 → 2), a record split across the wrap, a crash replayed after it.
- [x] **4 KiB-sector disks** — group headers each in their own block (`xfs_group_header`); they were read past the end of block 0's buffer.
- [x] **Directories give back emptied blocks** — data blocks and hash leaves (`xfs_dirshrink.c`); `xfs_repair` rejects an empty data block.
- [x] **FAT at `/boot`** — FAT12/16/32 with long names, read and written (`src/core/fat/`); the FAT labelled `BOOT`, or else the first FAT, is mounted at `/boot`. Host: `fsck.fat -n` and mtools on all three types (`fat_write_test`). Board: `§3: the FAT boot partition, read and written at /boot`.
- [x] **`lseek` and `ftruncate` on write descriptors** — both went through a lookup that only answers for read descriptors, so `lseek` was `EBADF` and `ftruncate` found no path; `SEEK_END` now uses the file's size on disk.
- [x] **Quotas, realtime, external logs** — quotas read and enforced incl. soft limits with grace via `minikern.time` clock port; realtime subvolume read/write (`xfs_rt_alloc`); external log attach/replay.
- [x] **`NEEDSREPAIR` refused** — a filesystem flagged as needing repair is refused at mount; covered by `xfs_qemu_test`.

---

## 4. Drivers and board hardware

### Open

- [~] **TRIM on the NVMe drive — needs the operator** (S) — Deallocate is built and gated on `ONCS`. The board's drive reports it supported, with deallocated blocks reading back undefined (`DLFEAT`). But the command itself has not run on silicon: the drive is one XFS holding the operator's data (`2026-09-12 20-49-06.mp4`), and a trim bug there loses it. **Needed from the operator:** a scratch partition or drive, or permission to trim this drive's free space. Then: `minikern.disk=nvme minikern.autotrim` on the board, and make `autotrim` the default.
- [ ] **TRIM on USB drives — needs the operator** (M) — After USB mass storage (below). Use SCSI `UNMAP` or `WRITE SAME(16)` per `READ CAPACITY(16)` `LBPME` and VPD `B0h`/`B2h`, as Linux's `sd` driver chooses. Fallback: ATA TRIM through SAT `ATA PASS-THROUGH(16)` (the channel SMART uses through a bridge), gated on IDENTIFY word 169 bit 0. Plus a deny-list by USB VID:PID, because some bridges advertise `UNMAP` and mishandle it. The block port's `discard` is what it plugs into.
- [ ] **USB mass storage — needs the operator** (L) — nothing is plugged into the board: the root ports and all four ports of the VL805's hub report empty (2026-11-01). Plug a USB stick into any socket. Then: BOT and UAS, and a SCSI layer, after the XHCI port leaves Polling (below). USB discard depends on it.
- [~] **Voltage scaling — needs the operator** (M) — Three of four operating points want 800 mV and run at 900 mV (measured, below). **The register map is now sourced** from mainline Linux (`include/linux/mfd/axp20x.h`, `drivers/regulator/axp20x-regulator.c`, `jh7110-common.dtsi`): the core rail `vdd_cpu` is **DCDC2, register 0x14**, 7-bit selector (bit 7 preserved), 500 mV + 10 mV × sel up to 0x46, then 1220 mV + 20 mV × (sel − 0x47) to 0x57; **800 mV = 0x1E, 1040 mV = 0x36** — which is where the old "0x36" came from (it is also the PMIC's I²C address on `i2c5` and the power-key register). Enable is 0x10 bit 1 (never clear it); 0x1A bit 6 says DCDC2/3 run dual-phase. Linux writes the selector in one step with no ramp. **Measured read-only (2026-11-01): 0x14 reads 0xA8 — selector 0x28, 900 mV** (bit 7 set, preserved by any write); DCDC1 and DCDC6 decode to 3.3 V, which confirms the map against the hardware; 0x1A = 0, not dual-phase. So the firmware already runs the cores at 900 mV at 1.5 GHz, not the 1040 mV the tree names, and the saving left is 900 → 800 mV at the three low points (`minikern.probe` prints the decoded rail). Writing it is the operator's call: raise voltage before clock and lower clock before voltage, clamped to 0x1E..0x28 (800..900 mV, never above what the firmware chose).
- [~] **eMMC — needs the operator** (S) — The DesignWare driver binds to both controllers, but the eMMC socket is empty. Test it once a module is fitted.

### Done

- [x] **The SD card under concurrency, and its writes (2026-11-03)** — (1) **one operation at a time**: the SD interrupt (default since 11-01) lets the kernel lock go while a transfer waits, and nothing stopped a second thread starting a command on the same controller — concurrent reads returned another read's bytes or ETIMEDOUT, so QuokkaOS loading three services from the card ran statsd on zeroed text (illegal instruction, stval 0) and fssd exited 253; reproduced on the pre-change kernel too. `irqwait_device_take/give` (sleeping when a thread can, the kernel lock held at the test-and-set) serialise `dw_read`/`dw_write`. (2) **writes stream (CMD25 + CMD12 + one programming wait)** instead of one CMD24 per block: 0.05–0.06 MB/s → 0.35–0.37 MB/s for 8 MiB with fsync, content read back identical both ways; `minikern.sdsinglewrites` is the control. (3) `minikern.disk=` now chooses the **root's** disk only: every other disk is attached (once per controller) and listed in `/proc/volumes`, never mounted — a card boot (`minikern.disk=sd`) used to have no NVMe at all. Board: "§4: concurrent reads from the SD card …" (3 rounds × 3 programs, 0 mismatches; the unlocked kernel failed every round), "§4: SD writes are streamed …". (4) **Runs, not blocks**: the buffer cache's flush wrote each dirty 4 KiB slot with its own device call, so each CMD25 carried 8 sectors and paid its own stop and programming wait; `bcache_set_gather` gives a cache a 16-block buffer and a flush writes consecutive dirty blocks as one run (a failed run is retried block by block and what fails stays dirty — host `bcache_test`), and a descriptor's write is staged 64 KiB at a time (was 16), one run per chunk. Measured, 8 MiB with fsync, content read back identical: **0.06 MB/s** (one CMD24 per block) → 0.37 (CMD25) → 0.63 (runs) → **1.6 MB/s** (64 KiB chunks).
- [x] **USB: the port that stayed in Polling — two bugs, and the hub behind it** — (1) every `PORTSC` write carried the value read back with only the change bits masked, and `PED` is write-one-to-*clear*: the reset enabled the port and its own acknowledgement disabled it ("connected, speed 3, Polling, not enabled"). Writes now start from `portsc_neutral` (power, indicator and wake enables only). (2) The port then enabled and Enable Slot timed out with the command ring running and nothing ever in the event ring: `wr64` wrote 64-bit registers high half first, and the VL805 commits on the high half, so the command ring, event ring and context array were all committed as address 0. Low half first, as the specification orders; the old order on the same image is the control (no completion). Ruled out on the way, each measured: the root port's bus mastering (firmware had it on), the inbound windows (identity over all DRAM on both controllers), caches (NVMe zeroes the same way and works). Also fixed: scratchpad pages (31 asked for, none given), DMA pages zeroed, the command ring's Link TRB pointing at 0, control transfers general (no-data and class requests, a wrapping ring). Board: port 1 enabled at high speed, slot 1 addressed, **2109:3431 class 09** — the VL805's own USB 2.0 hub — configured, its 4 ports powered and read (all empty).
- [x] **Tickless network** — the housekeeping beat was one 10 ms clock for every hook. Now each hook has its own interval (governor 250 ms, thermal 100 ms, watchdog 500 ms, display 100 ms, checks 1 s), and the network's says **when it is next due** (`timer_add_housekeeping_when`): the stack reports its own deadlines (`net_next_deadline_ms`: DHCP retransmits, renew/rebind/expiry, the ICMP bucket; `tcp_next_deadline_ms`: retransmit, TIME_WAIT, anything sendable), asked afresh whenever the scheduler arms, so a timer a syscall creates is seen without being announced; frames arrive by the device's interrupt, and the 10 ms poll remains only for a device without one. The terminal's poll became the UART's receive interrupt (`ttyread`: a typed line wakes a blocked `read`). Host-tested by driving the stack only at its deadlines (a lost segment is resent, a lease renewed). Board, spin window, 15 s, idle harts: **528 timer interrupts against 2,009** with `minikern.netbeat` (the control) — the network now costs what no network cost (~300 in 10 s); DHCP, DNS, netlink, link, VNC from the PC and QuokkaOS all pass. What remains is the governor and the thermal sampler, paid on each idle hart that arms for the same beat.
- [x] **SPI and PWM beyond the probe** — judged through the operator's existing 60–63 jumper by routing the signals onto those pads (signal numbers from Linux's `jh7110-pinfunc.h`). `/dev/spidev0.0`: `SPI_IOC_MESSAGE` (up to four full-duplex transfers), mode and word-size queries (mode 0, 8-bit; others refused), maximum speed; with `minikern.spi.jumper` (TXD out on 63, RXD in from 60) a program's bytes come back down the wire (63), unrouted they do not (39, the control). `/dev/pwmchip0`: Linux 6.13's PWM character device rather than sysfs (this kernel's synthetic files are not writable) — request/free per descriptor, round, exact-or-`EDOM`, set, read back, no phase (127). The counter runs at **51.2 MHz**, measured; and with `minikern.pwm.jumper` the kernel samples channel 0 on pad 60: at 25 % it reads 75 % high, at 75 % 25 % — the JH7110's PWM is inverted-polarity only, as StarFive's driver says. Mainline Linux has no driver for this PWM at all. (RTC: none fitted on this board.)
- [x] **I²C beyond the probe** — `/dev/i2c-N` for every bus the tree's `/aliases` name (four come up), numbered as Linux numbers them, root-only: `I2C_RDWR` with one message or a write-then-read pair to one address (repeated start), `I2C_FUNCS`; anything else refused rather than split. The bus driver's transfer is general now (`i2c_dw_transfer`), its old register calls facades over it. Board, read-only: "§4: /dev/i2c-5 from a program, the PMIC read" — the id registers `10 00 00 54` and the core rail `0xa8` through the user interface, three messages `EINVAL`, a bad array `EFAULT` (127).
- [x] **GPIO pad-function selection (pinmux)** — the 2-bit function-select field per sys pad (function 0 = GPIO), the layer under DOUT/DOEN this driver never wrote. Its layout comes from Linux's JH7110 sys pinctrl table (irregular, so tabulated: `gpio_jh7110_funcsel_of`, every run's ends host-tested; GPIO0-5 have none), and the direction calls now claim the pad first, as Linux's do. Measured: on this board's firmware **no** sys pad starts in a dedicated function (`minikern.gpio.funcs`) — StarFive's U-Boot routes JTAG through the input table, not the function select — and the pad-config bits were never the blocker either (0x09 is input-enable plus pull-up, 0x01 input-enable alone). Board: pad 63 put in function 1 reads back 1, and through the 60–63 jumper the wire works both ways once driving claims it; the control (`minikern.gpio.noclaim`) fails both ways. `minikern.gpio.claim=<c>:<pin>,…` claims named pads.
- [x] **The watchdog, armed and fed** — measured first: the counter runs at 24 MHz, and control bit 1 is the reset (armed and starved, the board came back through U-Boot; `minikern.wdtprobe`/`wdtreset` kept for the next person). `minikern.watchdog=<s>` arms it and the kernel feeds it once a second from the beat, so a kernel wedged on its lock is reset; `/dev/watchdog` (root, 0600) hands the feeding to a process as Linux's does — keep-alives, `WDIOC_GET/SETTIMEOUT`, one holder (`EBUSY`), the magic close handing it back; a close without it leaves it unfed. It is stopped at power-off, which fails on this board and would otherwise turn every halt into a reboot. Board: "§4: the watchdog, fed by the kernel", "§4: /dev/watchdog, held and handed back" (63), "§4: the watchdog resets a board nothing feeds". Found on the way: a refused second open ran `release` and dropped the real holder's claim.
- [x] **The first SD data read overran the FIFO** — the cause was U-Boot's internal DMA controller, which reads this card before handing over and was only disabled (`BMOD` 0), never reset. Found by measuring rather than by the two theories tried first: draining the FIFO in bursts (fewer register reads per word) changed nothing, and a trace of the failure (`minikern.mmctrace`, now kept) showed the card had sent exactly 512 bytes and the error came after the last word — with a host-side byte count of 8,420. Bring-up now resets the engine (`BMOD.SWR`) and clears `IDSTS`. Board, `minikern.disk=sd minikern.nomount`: a retry in 3 of 3 boots before, 0 of 4 after. The retry stays as a counted safety net.
- [x] **The thermal half** — the governor runs: `core/governor.c` asks the host-tested policy every 250 ms of the housekeeping beat and carries the answer to the divider (`kernel/govern.c`), with the die sensor's reading (an unreadable or implausible one is taken as critical) and the busiest hart's load (four U74s share one divider). Thermal mode by default — load taken as 100 %, so the board stays at 1.5 GHz unless hot and no benchmark moves; `minikern.governor=ondemand` follows load, `=off` stops it, `minikern.governor.throttle=<mC>` moves the throttle point. Host: `governor_test` (8 cases, fake sensor/load/divider). Board: "§4: the governor throttles on the die sensor" (throttle 20 °C, die 38 °C: 1.5 GHz → 750 → 500 → 375 MHz in 0.8 s, each step logged with its reason) and "§4: ondemand follows the load" (375 MHz idle, back to 1.5 GHz within 0.75 s of the spinner). **Found on the way: the beat had room for 4 hooks** and a board boot registers up to 8, every caller ignoring the refusal — the console poll, the HDMI refresh or `cpuwhy` could vanish silently by registration order. 12 now, and a refusal prints.

- [x] **TRIM** — a `discard` operation on the block port (through partitions and scaling), NVMe Dataset Management deallocate (gated on `ONCS`, `DLFEAT` recorded), an XFS trim pass over each group's free-space tree (flushed first, so only blocks free on disk are trimmed), `FITRIM` on a directory (`CAP_SYS_ADMIN`), and `minikern.autotrim` at boot (opt-in until the NVMe item above). No kernel threads, so a running system trims with `FITRIM` from user space, as `fstrim.timer` does. Host: `xfs_write_test` checks every free block is discarded and nothing else (the fake drive poisons what it discards). Board: `§4: TRIM on the RAM disk, judged by the device` and `§4: fstrim through FITRIM, from a program`. Writing it found two stale-data leaks, now fixed: a new block, and a block's tail after a truncate, showed the disk's old bytes.
- [x] **Ethernet driver (DesignWare GMAC 5.20)** — Link up at 1 Gbit/s on `@16040000`. The YT8531 PHY address is found by search, the MAC address is the one the firmware set, and MAC loopback works both ways (proved on the board, `drivers/dwmac.c`).
- [x] **Network stack over the GMAC** — `bring_up_network` falls back from virtio to dwmac. The board takes a real DHCP lease (192.168.86.247, 86400 s).
- [x] **SoC temperature sensor via `/proc`** — `starfive,jh7110-temp` reads ~38 °C. Out-of-range values are refused. `/proc` is a table of generators that snapshot at open (`kernel/procfs.c`, plausibility verdict checked on the board).
- [x] **Frequency scaling** — Four operating points (1500 MHz ÷1–4) set through one divider word in the system clock generator. Measured on the board at 100/50/33/25% (`drivers/cpufreq_jh7110.c`).
- [x] **SPI, I²C, PWM, watchdog probes** — pl022 loopback `a5→a5`, DW I²C signature `44570140`, PWM and watchdog counters move. Watchdog offsets were measured, not taken from the docs. No RTC is fitted (board).

---

## 5. Networking

### Open
- [ ] **Network configuration that survives a reboot** (S) — `ifconfig`/`route` change the stack through
  netlink since 2026-12-15, but a reboot is DHCP again. A QuokkaOS `net` service reading `/etc/conf.d/net` at
  boot is the place; the kernel needs nothing more. Also open there: link down, MTU and route metrics, and
  IPv6 addresses and routes beyond the link-local one.
- [~] **IPv6** (L) — **On the link, answering (2026-11-01):** a link-local address from the MAC (EUI-64, printed at boot), the all-nodes and solicited-node groups (the GMAC now passes multicast; the stack decides), Neighbor Discovery — a solicitation for our address answered and its sender learned, accepted only at hop limit 255; a reply to an unknown neighbour held while we ask, as IPv4 holds one for ARP — and ICMPv6 echo (rate-limited, never to a group). Host-tested (`ipv6_test`: frames and checksums built by the test, plus the hostile shapes — a zero-length option, forged hop limit, a payload length past the frame, a bad checksum); board: this machine pings `fe80::6ecf:39ff:fe00:b689` 5 of 5 and its neighbour table holds the board's MAC (suite case, twice, cold and warm cache). **Sockets (2026-11-01):** `AF_INET6` for UDP and TCP, **dual-stack** — an IPv4 peer is `::ffff:a.b.c.d` and travels as IPv4 (undone once, at the syscall boundary), unless `IPV6_V6ONLY`. Not optional: once `socket(AF_INET6)` works, Go listens on every wildcard port with one AF_INET6 socket, so every IPv4 server goes through the mapping. UDP and TCP over IPv6 share IPv4's port table and connection table (checksum over IPv6's pseudo-header, mandatory for UDP; TCP's MSS 20 bytes smaller); off the link is `ENETUNREACH`, as on a host with no route. Host: `ipv6_test` +6 cases (UDP in/out, zero-checksum refusal, handshake, an IPv4-only listener resetting an IPv6 SYN, connect on the link only). Board: `dualgo` (Go, `:7777`/`:7778` as any Go server listens) answers UDP and TCP over IPv4 and over IPv6 link-local from this machine — suite case 13 of 14; **the one failure is open**: the board answered nothing for the whole minute (the host's ARP stayed INCOMPLETE) although the stack counted every frame in and the GMAC dropped none. Not seen again in 13 runs since (2026-11-01/02), so it cannot be bisected yet; the end-of-boot report now prints the stack's drop counters, so the next occurrence says where frames stopped; DNS, VNC, netlink, QuokkaOS init and DHCP unchanged. `::1` does not exist (no IPv6 loopback), so Go's probe reports IPv6 off while IPv4 mapping is on — enough for dual-stack listening. Then **SLAAC — needs the operator**: this LAN has no router advertising a prefix (the PC has only a link-local address), so a global address cannot be judged here.

### Done
- [x] **`socketpair`** (2026-12-19) — Unix streams and datagrams. Not there: passing descriptors, `SOCK_SEQPACKET`.

- [x] **A Go program resolves names, and the board keeps time (2026-11-03)** — the synthesised `/etc/resolv.conf` opened and read but did not `stat` (ENOENT) or `fstat` (EBADF — no generated file answered `fstat`, `/proc` included), and Go's resolver, which checks both, fell back to `[::1]:53`: no name resolved on a card-booted board. Both answer as a regular file now. And **`clock_settime(CLOCK_REALTIME)`** (`CAP_SYS_TIME`, the 2020 floor `minikern.time` has; hostile case: its timespec read from kernel text) lets QuokkaOS's new `timesyncd` (own SNTP client, RFC 4330: originate-timestamp match, kiss-of-death and unsynchronised refusals) set the clock — the board has no RTC and a card boot no `minikern.time`, so it believed it was 1970 and an S3 server refused every signature as skewed. Board: "§5: a stock Go program resolves a name …"; a card boot's clock matched the PC's to the second 37 s after power-on.
- [x] **Bits lost across a blocking `recvfrom`** — no longer reproduces. It failed 4 of 4 runs when recorded; on 2026-11-01 the program was put back in its original shape (no `volatile` on the mask, no prints between the steps — the two things that had been changed to study it) and passed 4 of 4, and in its current shape 2 of 2. Which of the context-switch and signal fixes since then cured it is not identified; the case ("§5: two threads over a unix-domain socket") keeps guarding it.
- [x] **GMAC strict unicast filter** — the cause was the order of two register writes: the address registers reach the receive clock domain when the **low** word is written, and the driver wrote the low word first, so the filter matched against a high half (and an `AE` bit) it never received — while both read back perfectly from the register side. High word first, as Linux's stmmac does; the strict filter is now the default and the board runs promiscuous only with `minikern.netpromisc`. Board: with `minikern.netfilter` (the old lever) a netfs-loaded `timego` passed every step over unicast TCP; then as the default, "§5: a DHCP lease…", the QuokkaOS case and VNC from the PC pass, with `not-ours` down from a stream of other hosts' frames to 1.
- [x] **GMAC as the network device** — DHCP, ARP, ping, TCP and DNS all work on the board (see the unicast filter workaround above).
- [x] **Routing table** — Eight prefixes, longest-prefix match ranked together with the on-link subnet and the default route. Masks with holes are refused (`test/route_test.c`, 10 host cases).
- [x] **TCP SACK** — Kept by operator decision. The receiver builds coalesced blocks from the reassembly queue. The sender stops retransmitting at the first SACKed block, and forged blocks are discarded. There is no full RFC 6675 scoreboard (host test, both counters).
- [x] **Unix-domain sockets** — Stream and datagram, as a third `sock_ops` with names in a kernel table (exact for the abstract namespace). `src/userland/unixsock` exits 127 on the board.
- [x] **`netlink`** — `RTM_GETLINK`, `RTM_GETADDR` and `RTM_GETROUTE` answered synchronously, with `NLMSG_ERROR` for unimplemented requests. Board program 127/127, so Go's `net.Interfaces` works.
- [x] **DNS** — `/etc/resolv.conf` is synthesised from the DHCP lease. `src/userland/resolve` exits 31 on the board. This work also added the GMAC interrupt (`interrupts-extended`) and fixed the `AE` bit.

---

## 6. Security

### Open

### Done
- [x] **A full descriptor table gave files back twice** (2026-12-19) — `socket`, `accept` and both ends of a pty put the file again
  after `fd_install` had; any program could ask for that with a low `RLIMIT_NOFILE`. `accept` also dropped the connection it
  had no place for; it waits now, as on Linux. `tests/userland/closing`.
- [x] **A descriptor closed under a sleeping call was a use after free** (2026-12-19) — one thread in `read`, another closes: the
  kernel jumped through the freed file, for any user. Calls hold what they act on now (`fd_use`). `tests/userland/closing`: 7
  checks, the kernel before dies at the first; Linux agrees (the GPU's check only there where a GPU is).
- [x] **The CVE suite's three named gaps** — `sigframe.elf` (board, "§6: hostile signal frames, a full descriptor table, a path pulled away", 127): a signal delivered onto a stack pointer aimed at the kernel or at nothing, `rt_sigreturn` through such a pointer, the descriptor table filled to `EMFILE` and recovered, and a path argument unmapped and remapped by another thread through 3,000 `openat`s. Each hostile case runs in a child; the parent reporting is the kernel surviving. **It found the worst bug of the round: signal delivery wrote its 1,088-byte frame wherever the thread's `sp` pointed, unchecked** — the control (check removed) wrote it over kernel memory at `ffffffc0003ffbc0` without a fault. Delivery now writes only where `uspace_can_write` allows and otherwise ends the process with SIGSEGV (handler reset first, as Linux's `force_sigsegv`), `rt_sigreturn` reads only where `uspace_can_read` allows, a forged or clobbered frame ends the process instead of returning (its `ecall` never steps, so it re-ran for ever), and each refusal is printed — the case requires the "not written" lines, which the control lacks. The standing obligation — a case for every new syscall and every CVE class (Rule 25.2) — is now a rule in CLAUDE.md §5, not an item.
- [x] **W^X for user mappings** — `mmap` and `mprotect` refuse a mapping both writable and executable with `EACCES` (Linux's answer under SELinux `execmem`); the JIT's write-then-flip to read-and-execute still works. `minikern.allowwx` is the control. Board: "§6: W^X — no page both writable and executable" exits 63 (all six checks); the control exits 58 (the two refusals let through, nothing else changed).
- [x] **Permission checks on every mutating path** — `kernel/perm.c`: write-open, create (`O_CREAT`/`O_EXCL`), mkdir, unlink, rename, link, symlink, chmod, chown, utimensat, truncate, execve; every `*at` call resolves its `dirfd`. Board `permgo` (re-run 2026-11-01): as uid 1000 every write to a root-owned file is refused.
- [x] **The kernel's direct map is randomised** — a random 1 GiB slot per boot, seeded from `/chosen` `kaslr-seed`/`rng-seed` and the timer (`minikern.nokaslr` is the control). The kernel image itself stays at its link address: tried as a PIE and reverted, by the operator's decision (2026-10-29).
- [x] **Capabilities and `seccomp`** — 41 capabilities with full sets, `capget`/`capset` v3, and seccomp strict plus classic-BPF filter mode checked before the syscall table. There are no file capabilities. Board: `minikern.privsep` exits 0.
- [x] **ASLR** — Stack, trampoline, `mmap` floor and heap gap are each randomised by ~12 bits, with the trap path feeding the entropy pool. Proved on the board across two runs. `minikern.noaslr` turns it off.
- [x] **CVE regression suite (Rule 25)** — Host parser cases for the device tree, XFS, partitions and ELF (`//:cve`), plus `minikern.hostile=1` on the board (accepted-bitmask 0). It found and fixed three real defects.

---

## 7. Boot and delivery

### Open

### Done
- [x] **Local boot from SD** — the board boots unattended from the card's FAT partition (saved `bootcmd` + boot menu default, `docs/BOOTING.md`); root by `ROOT` label, or netfs. A FAT-only card no longer takes the FAT as its root. Board 2026-10-29: power-on to QuokkaOS serving `statsd` in 55 s; netboot 30/30 clean after the YT8531 RGMII-delay fix. The raw-partition variant is dropped (operator).
- [x] **Own netboot** — `minikern.netboot[=<ip>]` fetches the root image over MKNB (`kernel/netboot.c`, up to 64 MiB, `minikern.rootfs.sha256=` and `minikern.netboot.key=` pin an Ed25519-signed server) into the RAM-disk root; server `src/go/tools/mknbserver`.
- [x] **Describe an unknown board** — `minikern.mem=`, Linux `earlycon=uart8250,…`, `minikern.timebase=` replace the tree's values (`core/boardspec.c`). Host `boardspec_test`; board: all three applied.
- [x] **Kernel in the top half** (M) — The kernel runs only high (linked at `0xffffffc000200000`), and since step C a process's table carries only the kernel's top-half root entries: the identity map of RAM is not reachable from user tables at all. Every physical-address-as-pointer use goes through `mmu_phys_to_virt` (page tables, frames, kernel stacks, the loader, swap, disk buffers); `mmu: N identity addresses converted after the switch` counts any that are missed (0 on every board case). `minikern.lowmap` restores the old sharing as the control. `copy_in`/`copy_out` take user addresses and were rightly left alone — converting them was the likely cause of the old attempt's `fork` hang.

---

## 8. Performance

### Open

- **A system call costs about 10.5 µs on the board, whatever it does** (measured 2026-12-19: `getpid` 10.5 to 11.6 µs;
  an unknown number costs the same, so it is the trap path, not the call). It was 21 µs until the thread states got an
  array of their own: counting who wants to run, on every return to user, read 512 entries a kilobyte apart. It is not
  the emulated clock: `rdtime` is 0.4 µs. Not yet looked at: the remote fence, `sched_arm_timer`'s firmware call, the
  lock's own records, the core's clock rate under the governor. Linux answers in well under 1 µs.
- **The processor runs at 1.0 GHz, and the kernel says 1.5** (measured 2026-12-20) — PLL0 reads 24 MHz × 83⅓ ÷ 2 = 1000 MHz
  (syscon `0x18`–`0x24`: `004dea80 00000053 55555555 00b02601`), which is how U-Boot leaves it. `cpufreq_jh7110.c` takes the
  device tree's top point for what divider 1 gives, so every rate it prints is a half too high. Linux sets PLL0 to 1500 MHz
  itself. Two steps: say the true rate (S: read PLL0 as `crg_pll2_hz` reads PLL2), which is safe; and run at 1.5 GHz, whose
  operating point asks for 1.04 V: **the operator's decision**, as voltages are not to be touched here. It is why programs
  that mostly compute are slower than under Linux (`refs/minikern/2026-12-20-speed.txt`).
- **`munmap` of much memory in single pages is one long hold of the kernel lock** (seen 2026-12-19): 1.9 GiB, half of it
  present as 4 KiB pages, takes 8 s in QEMU, and every other hart waits. Not measured on the board. It could let the lock go
  between steps, as `areas.c` does. The `klock` lines' "us at 1 GHz" are about three times too large in QEMU, whose cycle
  counter is the host's.

### Done
- [x] **NVMe beyond 334 MB/s — measured: the link is the ceiling, and a 1 MiB read was broken** — before building queue depth, the curve (reads only, `minikern.nomount minikern.nodisklog`): 4 KiB 230 MB/s, 64 KiB 333, 256 KiB 338, and **1 MiB failed**. The driver never read the drive's MDTS and sent up to its PRP list's 2 MiB; the drive allows 256 KiB (MDTS 6), so requests are now split by it (`take_transfer_limit`) and 1 MiB reads 337 MB/s. The link the drive trained to is now read and printed: **gen2 ×1** (the drive can do gen3 ×4), 128 B payload — 500 MB/s raw, ~420 after TLP overhead. Throughput is flat from 64 KiB to 1 MiB although 256 KiB commands are a quarter as many, so the gaps between commands are not what limits it, and more commands in flight cannot lift sequential reads past the link. Small reads (4 KiB, 230 MB/s) are latency-bound, but this kernel's block interface is synchronous — one request outstanding — so queue depth there needs an asynchronous block layer first, which nothing here asks for.
- [x] **2 MiB pages zeroed out of the lock** — the longest hold left in a Go run after the console work was a store page fault zeroing a transparent huge page (gone with `minikern.nothp`). Two steps: frames are zeroed and copied a 64-bit word at a time, not a byte (4.85 → 2.56 ms; what is left is DRAM bandwidth), and a pool of four zeroed 2 MiB blocks is kept — filled at boot, refilled by idle harts 256 KiB at a time **with the lock released**, after the hart has unloaded any process table. Filling only from idle harts left one fault zeroing inline in every run whatever the pool size (2, 4 and 8 tried): idle harts reach the idle loop only when a program starts. The program's longest hold: **2.0 ms → 184–234 µs** (`go_lock_hold_us`; control `minikern.nozeroahead`, 2.0 ms); every huge page of the run came from the pool. Go speedup unchanged (2.1–3.3×).
- [x] **Long work out of the tick — console output, measured and moved** — the record's "8.2 ms in the timer interrupt" was stale; measured per cause on 2026-11-01 (`klock` now names an external interrupt's PLIC source, and keeps a second longest-hold record from the program's start, so boot's one-offs stop hiding the steady state). In a Go run the holds were, in turn: **`mmap` 62 ms** — a per-4 KiB lookup over a 64 MiB `MAP_FIXED` arena; ranges now stride over empty table spans (`pgtable_empty_span`, host-tested, also used by `fork`'s copy) → gone; **`clone` 8.5 ms** — a leftover diagnostic `kprintf` at 115200 baud; **`write` 8.0 ms** — the program's own console output sent byte by byte with the lock held. Program output is now **queued** (`core/txring`, 16 KiB) and the UART's transmit interrupt feeds the FIFO, whose depth was measured (16 bytes: whole at 16, lines lost at 32 — the part's parameter register reads 0). Kernel lines stay synchronous so they survive a hang, and send the queue first to keep order; the routine ones that landed inside programs (a futex `EAGAIN` trace, the deliberate nil-dereference's `demand:` line, the per-hart timer check, the boot's ping replies) are now behind `minikern.errors`, said only when wrong, or counted for the end report. The program's longest hold: **8.0 → 4.85 ms** (`go_lock_hold_us` in `bench.py`); `minikern.consolesync` is the control (8.0 ms in `write`). Boot's own longest is the DHCP reply in the GMAC interrupt, once.
- [x] **Interrupt-driven I/O** — SD completions by interrupt are now the default (`minikern.mmcpoll` keeps polling): 15.6 MB/s at 50 MHz and a mounted boot's writes clean through it. **NVMe's interrupt works** (`minikern.nvmeirq`, first waited command woken, 64 MiB at 291 MB/s against 331 polled). What had been recorded as a PCIe demultiplexer problem and an `irqwait` that ignored its deadline was neither: measured, a completion sets INTA (bit 24 of `+184`, as assumed) and reaches PLIC source 57, and `irqwait` timed out at exactly its 2 s. The fault was in the order of two calls — the handler masked its source and the trap then completed the claim, and **the PLIC ignores a completion for a source that is not enabled**, so the gateway never forwarded 57 again after the stale assertion that fires at arming. Handlers now ask for the mask *after* completion (`irq_mask_when_completed`), and `submit` re-enables the source per command. NVMe interrupts stay opt-in: the default would put every write to the operator's data drive through a path proven on reads only.
- [x] **SD at 16.2 MB/s, from 8.2** — high-speed mode: `CMD6` switches the card (its 64-byte status read and checked; `CMD6` gets an explicit data flag, since `ACMD6` shares its index), then the 50 MHz input undivided. At 50 MHz the stream failed its data CRC in the third block every time, with 126 of 128 FIFO words held — the FIFO filling mid-block — so the card read threshold now holds the card between blocks until one fits (a 32-phase sample sweep tried first passed at every phase and was dropped). The ceiling after that was the CPU's drain, two register reads per word: the FIFO is now emptied in bursts by its level. Board, `minikern.diskbench=16:16`: 8,308 → **16,173 KiB/s**; the control `minikern.sdhs=0` gives 9,486 (the burst drain alone); a write round trip and a mounted boot (FAT and XFS, log rotation) clean at 50 MHz. Internal DMA would be the next step past this.
- [x] **The spinner's hart: 0 timer interrupts, not ~400** — the benchmark's first run read the `smp: switches/ticks` line, which counts from boot, and so folded the boot hart's periodic start-up into a figure meant for one busy thread; every image back to `b266fce` read the same, which looked like an old regression. The spin test now reports its own window (`spin: timer interrupts in the window by hart`): the spinner's hart takes **0** in 15 s, the idle harts ~607 each (the beat, which thermal sampling keeps alive on every boot, moving between them), and `minikern.periodic=1` gives 1,503–1,505 on every hart. `bench.py` reads the window and holds the spinner to a ceiling of 5.
- [x] **Big kernel lock — not split (operator decision)** — Measured on 4 harts: 8.1% of acquisitions wait and the average hold is ~6 µs, so the outliers are one long section. `klock_tag` names the cause (board).
- [x] **`me()` without a scan** — `index_by_id[]` is filled after hart enumeration, which leaves `sscratch` untouched. `smp_hart_misses` is now reported (0 on four harts, board).

---

## 9. Testing and tooling

### Open

### Done
- [x] **Board benchmark suite** — `test/hil/bench.py` boots the board for every figure in `docs/BENCHMARKS.md` (Go 8-unit speedup ×5, NVMe and SD reads, the spinner's interrupts, missed pokes and lost deadlines), reads each with the expression the doc gives a person, appends every reading to `docs/benchmarks.tsv`, and fails on a measure that regressed past its own run-to-run spread, on a must-be-zero counter that is not, and on a measure that produced no reading. Disks are only read: `minikern.nomount` (new) attaches the device and mounts nothing. First run: 6 of 6, row `9edc86b77`+ in BENCHMARKS.md — and it found the item below.
- [x] **Fuzzing harness** — four libFuzzer harnesses (`test/fuzz/`), one per parser of outside input: ELF, device tree, EDID, and the start of an XFS disk (mount, replay, walk the root, read attributes and file heads). Each is built twice: `<name>_replay`, a `cc_test` in the `cve` suite that replays every committed input under the monorepo's central corpus (`//testdata/fuzz/kernel/<Name>/`, staged by the same `fuzz_corpus` rule the Go fuzz tests use), and `<name>`, the `manual` libFuzzer binary `gen_fuzz_c.sh <name> [seconds]` builds with the whole tree instrumented (coverage, ASan, UBSan; clang in its own output base, because the host toolchain is gcc) and harvests crashers from. The XFS harness reseals every v5 checksum it recognises, or the fuzzer spends its run proving the CRC check works (482 edges → 640). **Found on its first run: the superblock's log fields were used as shift counts before they were checked** — `dirblklog` 255 is undefined behaviour in `take_geometry`, and `inodesize` 0 divided by zero in `check_geometry`; both bounded (`pow2_or_zero`), the crasher kept as a seed. Then clean: EDID 84 M, ELF 100 M, FDT 1.6 M, XFS 2.6 M + 18 M inputs.
- [x] **Coverage** — `gen_coverage.sh`: `bazel coverage` over the host tests (the rest is cross-built and cannot link a coverage runtime), LCOV kept as `coverage.lcov`, a per-directory summary printed. First reading: **86.9 %** of the 13,467 lines the host tests compile; XFS 85.8 %. Not sent to Sonar: the server has no C analyser (CLAUDE.md §2).
- [x] **QEMU suite repaired** — the timestamped log and the kernel's move broke all ten `*_qemu_test` targets; fixed, kept `manual` and sidelined.
- [x] **Fault reports blamed user code for kernel faults** — the origin is decided from the kernel's own table (`PTE_U` absent = kernel); board-verified both ways.
- [x] **Stale symbol twin** — `scripts/whereis.sh` rebuilds `minikern_board_elf` before symbolising.

## 10. Display and graphics

Built bottom to top (operator, 2026-10-31): a framebuffer the kernel owns, then 2D output on the board's
HDMI, then GL in user space. Research: the HDMI bring-up register sequence and the acceleration options are
summarised in `docs/DISPLAY.md`.

### Open

- [~] **HDMI: a picture confirmed by eye — needs the operator** (S) — the scanout runs on silicon (below), but
  no monitor is attached to the board (hot-plug low, so no EDID either). With a monitor on the HDMI port:
  boot `minikern.hdmi=1920x1080` with `fbdemo.elf` and check the colour-bar order (white, yellow, cyan, green,
  magenta, red, blue, black), a smooth grey ramp and a moving white square; then the EDID line in the log.
  On a TV, also boot with `minikern.hdmimode=hdmi` (HDMI mode with an AVI infoframe) and check it shows.
  And `minikern.hdmicursor`: a white arrow with a black outline at the screen's centre.
  And `minikern.hdmi=auto`: the log should name the monitor and the mode it prefers.
  Last, whether the controller snoops the L2: a build with the beat's flush removed — if `fbdemo`'s square
  still moves smoothly, the flushes are unnecessary.
- [ ] **The pixel clock assumes the wrong PLL2 rate** (S, seen 2026-12-19) — `display_jh7110.c` divides 1188 MHz, but this
  board's firmware runs PLL2 at 1228.8 (read from its registers by `crg_pll2_hz`, and by Linux's clock driver). So 1080p is
  sent at 153.6 MHz instead of 148.5: 62 Hz, 3.4 % fast, which some monitors refuse. Divide what `crg_pll2_hz` says and report
  how far off the nearest divider is; setting PLL2 itself would move the buses and the GPU too. Check with the picture by eye.
- [~] **Acceleration** — the cursor plane is done (below). **Overlay 0 and its scaler (2026-11-02):** `dc8200_overlay_show` — ARGB8888 source, position, opaque blend above the primary, the scaler with our own linear 17×9 filter (`display_scaler_kernel`, `display_scale_factor`, host-tested) — registers from StarFive's vendor driver, facts only (DISPLAY.md §4.7). With no monitor and no write-back, **the controller's undocumented debug counters are the evidence**: a sweep found select 7 counting overlay 0's 128-byte read bursts — 512 a frame for a 128×128 source at 1:1 *and* scaled 2× (the scaler reads the source), 128 for 64×64 scaled to 256, 0 hidden — with the primary's 64,800 alongside (select 0) and the output's 2,073,600 pixels (select 4). Board: "§10: overlay 0 fetches its source, scaled or not, and stops when hidden" (`minikern.hdmioverlay`, 2 of 2), cursor/scanout/dirty-flush cases unchanged. **For programs (2026-11-02):** `/dev/fb0` carries a 4 MiB overlay area, mapped at its own offset (`FB_OVERLAY_MMAP_OFFSET`, 1 GiB — so a mapping past the frame is still refused, which `fbtest` checks; read/write/lseek see only the frame), and `MINIKERN_FBIO_OVERLAY` (`_IOW('F', 0x41, struct fb_overlay)`) shows a rectangle of it on overlay 0 — offset, stride, size, position, output size; width 0 takes it down, and so does closing the descriptor that put it up. Checked by `fbinfo_overlay_ok` (host-tested: inside the area with 64-bit arithmetic, 128-byte aligned, wholly on screen, 8× up to 2× down) before the controller is given an address — always inside memory the device owns, never a program's pointer. The picture is flushed on the display beat like the frame. Board: "§10: a program's picture on the overlay plane, scaled, and taken down on close" — `fboverlay` 15 of 15, the controller fetching its 128×128 card at 511–512 bursts a frame while shown at 256×256 (`minikern.overlaycheck`). **Left: the by-eye check** (part of the HDMI-by-eye item above). **The CPU baseline:** a 1080p frame is filled at 1,144 MB/s (7.2 ms) and copied at 738 MB/s (11.2 ms — two thirds of a 60 Hz frame for one blit) with 64-bit stores (`memspeed`, suite case), and flushed from the L2 in 2,227 µs (below). There is no blitter; the PowerVR BXE-4-32 is an XL project of its own (closed MIPS firmware, ~35k-line reference driver, unsupported in Mesa).

### Scrapped for now (operator, 2026-11-01)

- **GL in user space, and the C stack on top of the kernel (musl).** No further work on user-space GL
  or on growing the musl-based C runtime. What exists stays: musl 1.2.5 and the compiler-rt routines
  remain vendored under `third_party/c/`, because `fbtest.elf` and `fbdemo.elf` link against them and
  their board cases pass. The item as it stood: own small software GL or Mesa's software renderers;
  Mesa would need a minimal KMS (`/dev/dri/card0`: dumb buffers, page flip).

### Done
- [x] **Cache maintenance, smarter** — dirty rectangles, as DRM's `DIRTYFB`: `MINIKERN_FBIO_DIRTY` on `/dev/fb0` names a changed rectangle, the kernel keeps the union of the rows marked (clipped by `fbinfo_dirty_rows`, host-tested), and the 10 Hz beat flushes only those — while any descriptor that marked is open; a program that never marks keeps the whole-frame flush. Board: "§10: only the rows a program marked are flushed" — 32 rows, 245,760 of 8,294,400 bytes in 269 µs against 2,227 µs for a frame; the plain framebuffer client unchanged. Whether the controller snoops the L2 at all (which would make the flush unnecessary) still needs a monitor: it joins the by-eye check.
- [x] **Mode from the EDID** — `minikern.hdmi=auto` powers and clocks the display before any framebuffer exists, reads the monitor's EDID, and takes its preferred timing when the transmitter has settings for that size and the pixel clock is the mode's within 1 % (`display_mode_for_monitor`, host-tested: 1080p and 720p at 60 and 59.94 Hz chosen; 1366×768 and 1080p30 not guessed at); otherwise 1920×1080, saying why. `/dev/fb0` is then sized from the chosen mode (both modes' lines are multiples of the controller's 128-byte pitch). Board, no monitor attached: "§10: HDMI mode chosen from the monitor, or the default without one" — hot-plug low, the default, scanning out. With a monitor it is part of the by-eye check above.
- [x] **The hardware cursor** — the first of the DC8200's planes in use: a 32×32 ARGB8888 arrow (`display_cursor_arrow`, host-tested) in the kernel's image (below 4 GiB, as the controller's 32-bit addresses need), loaded and placed through display 0's cursor block from the mainline cross-check (`dc8200_cursor_show`). `minikern.hdmicursor` puts it at the screen's centre. Board: "§10: the hardware cursor, placed and read back" — config `0x0E`, our address, 960,540. Whether it shows is part of the by-eye check above.
- [x] **A way to see the VFB from the PC** — QuokkaOS `vncd` (`userland/quokkaos/cmd/vncd`): RFB 3.8, view only, raw encoding in any true-colour format a viewer asks for, incremental updates by 64-pixel tiles, behind VNC authentication with the password re-read from a 0600 file for every attempt (an exposed file is refused), a per-address lockout after five failures, a session cap and a handshake deadline. Host: `rfb_test` and `rfb_cve_test` (the RealVNC "None" bypass, the LibVNCServer cut-text and encoding-count lengths, impossible pixel formats, off-screen update rectangles, brute force, slow handshakes, connection floods). Board: "§10: the VFB seen from the PC over VNC" — vncd off netfs on the board, judged from this machine by `vncprobe`: a wrong password refused, then 640x480 "minikern" and a full update of 1,228,800 bytes.
- [x] **AVI infoframe / HDMI mode** — `minikern.hdmimode=hdmi` frames the mode in HDMI mode (0x52 bit 1) and loads the AVI infoframe for its VIC into the packet buffer (0x9F = 6, bytes from 0xA0, version and checksum included — the vendor's buffer omits both); DVI stays the default, as every monitor takes it. Board: "§10: HDMI mode with an AVI infoframe" — the mode bit set, the infoframe for VIC 16 read back as sent, the scanout at 30 frames in 0.5 s. Whether a TV accepts it joins the operator's by-eye check above.
- [x] **Permissions on `/dev/fb0`** — root's and the `video` group's, 0660, as on Linux (gid 39, Fedora's; `minikern.videogid=` overrides). A registered device now carries an owner and mode that `stat` reports (synthfs) and `open` enforces (`uspace_may_access`); the memory devices and the console stay 0666. Board: in "§10: /dev/fb0 reads, writes and seeks…", a uid-1000 child outside the group gets `EACCES`, one in group 39 is let in.
- [x] **`read`/`write`/`lseek` on `/dev/fb0`** — a positional device keeps its offset in the descriptor (`struct file.pos`), `read`/`write` are `pread`/`pwrite` there, and `lseek` works on any device with `pread` and a `size` op (`SEEK_END` = the framebuffer's length); `fdobjects_seek` split into `seek_span`/`seek_store`. Board: the same case exits 127 — write, seek back, read the same bytes, position 4, `SEEK_END` = `smem_len`, 0 at the end.

- [x] **HDMI scanout of `/dev/fb0`** — `minikern.hdmi=1920x1080` or `1280x720` (`drivers/display_jh7110.c`): HPD
- [x] **The pixel clock from the transmitter's PLL (plan E2.5, 2026-12-20)** — the divider of PLL2 was written for 1188 MHz, and PLL2 runs at 1228.8, so every picture went out at 62.06 Hz. Once the transmitter's PLLs lock, `dc8200_pix0` is moved to mux 1 (`hdmitx0_pixelclk`, as StarFive's Linux does) with its gate closed; a scanout that does not run there falls back to the divider and says so. The rate is now timed, not counted: 30 vsyncs against the 4 MHz timer (`display_measured_mhz`, host-tested). Board: 59.999 Hz at 1080p, 60.000 at 720p, no underflow; `minikern.hdmiclk=divider` is the control, 62.060 Hz. `/proc/display` gives the state. Evidence `refs/minikern/2026-12-20-display-clock.txt`.
- [~] **Hibernation (plan S1, docs/power/hibernate-plan.md, 2026-12-21)** — the image format and its checks (`core/hibimage`, host-tested and fuzzed, `//kernel:hibimg`); the freezer (`sched_freeze_all`, 1,000 cycles under the Go gate); hibernating (`kernel/hibernate.c`: freeze, flush, reserve, the other harts parked in the firmware, a snapshot on the boot hart with interrupts off, the image through `/hibernate`'s blocks) and restoring at boot (`kernel/hibresume.c`, `arch/riscv/hibtramp.S`: checked against build, RAM, volume and log position; pages read into frames no saved page goes to; header cleared; the saved hart started at a trampoline that copies with translation off and lands in the saved kernel through `stvec`). Board: a Go counter carried on across hibernate, reboot and restore; a stale image and another build's image refused. **Left (S1.6, S1.7):** devices started afresh in the restored kernel (NVMe is left disabled, the network and the thermal sensor are not up), `/sys/power` and the `hibernate` command. **Found:** `dd` through this kernel's XFS slows below 1 MB/s past 1 GB (so `/hibernate` is 1.27 GB, not the plan's 4 GiB); the boot check reports 21 inodes in group 1 carrying their group-relative number (`calls itself`), present before this work, writing nothing.
- [x] **The vsync interrupt and flips at a vsync (plan E2.6, 2026-12-20)** — DC8200's vsync (PLIC 95) has a handler (`drivers/display_vsync.c`) that counts frames in a `vsync_book` (host-tested: lost frames, flips taken or late) and flips the primary plane: the address written with the commit bit clear, then set (`dc8200_flip`). **The controller clears that bit when it latches**, so a bit still set at the next vsync is a late flip. To meet a 16.7 ms deadline under a lock held up to 44 ms, external interrupts are claimed before the lock and a `lockless` handler runs at once; such a source is routed to every hart (`plic_route_everywhere`), and a hart waiting for the lock serves it from the wait (`klock_set_waiting_hook`). Board: 10,000 flips from the boot, all taken, none late, none lost, gaps 16,649 to 16,688 µs (`minikern.hdmiflip`). Evidence `refs/minikern/2026-12-20-vsync-flips.txt`.
- [~] **On by default, hot-plug, freeze (plan E2.11, 2026-12-20, Matt's decision)** — with no option the display starts at 1920x1080; `minikern.hdmi=off` turns it off, `minikern.vfb=` alone is still a framebuffer with no display. Without a monitor it starts frozen: the controller stopped (`dc8200_stop`), `pix0`, `pix1` and the LCD clock gated, the transmitter blacked and powered down with both PLLs (`inno_hdmi_power_down`). The refresh beat reads GPIO 15, which works with those clocks gated; three readings in a row (`core/hotplug`, host-tested) thaw it on a plug or freeze it on an unplug, and the frame is not flushed while frozen. `minikern.hdmicycle=N` freezes and thaws N times, proving each (gates closed and no vsync; then the rate): 20 of 20 on the board, ~230 ms each. **Left: a real unplug and plug, by Matt.**
  and the PMIC rails read, DDC/HPD pins given to the transmitter (`gpio_jh7110_set_function`/`route_input`),
  VOUT powered (`pmu_jh7110.c`), syscrg and voutcrg clocks and resets (`CRG_VOUT`), the transmitter's PLLs
  locked in DVI mode (`inno_hdmi.c`), the DC8200 primary plane on display 0 (`dc8200.c`), the frame flushed
  from the L2 (`ccache_jh7110.c`). Board: DC revision 0x5720, PLLs locked, 31 vsyncs in 0.5 s at both modes,
  no underflow; fbtest 255 at 1080p while scanned out. Timings, register words, infoframe and EDID are pure
  and host-tested (`display_mode_test`), the EDID reader is in the CVE suite (`edid_cve_test`, guard pages).
- [x] **Virtual framebuffer `/dev/fb0`** — `minikern.vfb=<w>x<h>`, XRGB8888, one contiguous run of frames.
  `FBIOGET_VSCREENINFO`/`FSCREENINFO`, `FBIOPUT_VSCREENINFO` (the current mode only), `FBIOPAN_DISPLAY` (origin),
  `FBIOBLANK`; `pread`/`pwrite`; `mmap(MAP_SHARED)` maps the device's own frames, shared on `fork`. Board: a
  musl fbdev client passes all eight checks (`§10:` cases, 255).
- [x] **`MAP_SHARED` for devices** — `file_ops.map_page`, `VMA_SHARED`; refused (and said once) for anonymous
  memory and regular files, `EACCES` past the descriptor's mode, `EINVAL` past the device's end.
- [x] **musl user space** — `third_party/c/musl` (1.2.5) + compiler-rt binary128 routines; `musl_binary`. Board:
  stdio, malloc and `strtold` (`§10: a program built against musl runs`).
- [x] **`mprotect` after `fork` broke copy-on-write** — found while building the above: a still-shared page was
  re-mapped writable. Fixed (`protected_bits`); board control `minikern.protectshares` fails the check (191).
