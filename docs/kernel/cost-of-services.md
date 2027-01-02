# What the kernel's services cost, and the tools that say so

Started 2027-01-01 from one question (Matt: "I do not accept that our native apps are instant and firefox takes
1 minute to start... Cheap TV chips can play YT"). The answer found that day: **the browser is not what is slow
here; this kernel is.** This file keeps the evidence, the tools and the list of what is left.

## The evidence

**The same Firefox binary, headless, same board, same profile, launch to its first navigation:**

| | RIO (as it was) | Linux 7.3.9 from RAM |
|---|---|---|
| Launch to navigation | 7.6 s | 2.5 s (3.85 s in its first runs) |
| The whole run (ten page loads, exit) | 20.5 s | 7.5 to 10 s |
| Firefox's own processor time | 26 s | 16 to 19.5 s |
| **The kernel's processor time** | **32 s** | **3.3 s** |

With RIO's own C library put in Linux's place the Linux figures do not move (2.5 s): the C library is not it.
Another allocator preloaded under RIO (mimalloc, jemalloc) gives 10%: not it either.

**`kbench`** (`tests/userland/kbench`, one static binary on both systems), nanoseconds each; the desktop was
running on RIO and nothing on Linux, so a RIO figure includes sharing the processors:

| Service | Linux | RIO was | RIO 2027-01-01 | now / Linux |
|---|---|---|---|---|
| a system call that does nothing | 222 | 7,373 | 3,219 | 14.5 |
| a mapping made and dropped | 10,374 | 23,492 | 15,011 | 1.4 |
| a fresh page written (a fault) | 5,734 | 13,489 | 8,681 | 1.5 |
| a mapping's rights changed | 4,312 | 22,264 | 17,797 | 4.1 |
| a file opened and closed | 5,130 | 132,722 | 134,964 | 26 |
| a file asked about (`stat`) | 2,980 | 74,926 | 78,721, then **2,600** with the kept answers (below) | 26, then **0.9** |
| a cached 4 KiB page read (`pread`) | 2,604 | 52,662 | 49,567 | 19 |
| a file's page mapped and read | 2,130 | 79,076 | 70,901 | 33 |
| the hart given up | 1,440 | 13,400 | 7,958 | 5.5 |
| a ready descriptor polled | 845 | 12,674 | 7,268 | 8.6 |
| a byte through two pipes and back | 23,253 | 254,148 | 174,473 | 7.5 |
| a turn through a condition and back (futex) | 21,422 | 51,940 | 52,703 | 2.5 |
| a thread made and joined | 114,072 | 212,478 | 176,058 | 1.5 |
| a process made and reaped | 227,701 | 874,849 | 760,332 | 3.3 |
| four threads: the do-nothing call | 229 | 29,277 | 14,114 | 62 |
| four threads: a file opened and closed | 5,939 | 540,124 | 541,666 | 91 |
| four threads: a cached page read | 2,961 | 221,104 | 206,294 | 70 |

Linux's own run is `refs/linux-oracle/2027-01-01-kbench-linux-7.3.9.txt`.

## What was found and done that day

1. **The time was read from the firmware at every turn.** `rdtime` traps into OpenSBI on this chip (427 cycles
   a read); a trap from a program read it four times and a system call six, to account user time, time each
   call and feed the vDSO. The cycle counter is the processor's own (3 cycles). `timer_ns` now answers from it
   between real readings a millisecond apart, each hart calibrating a cycle's length from its own two last
   readings and forgetting them across a wait for an interrupt (`arch/riscv/timer.c`). 52 million answers to
   0.25 million firmware reads in the first minutes. `minikern.slowclock` is the control.
2. **The plain return to a program** (plan K4.2 stage 1) was built and stress-tested and still off. It is the
   default now; `minikern.fullreturn` is the control.
3. **A lock for each address space** (plan K4.3 step 4b) likewise: simple page faults take no kernel lock. The
   default now; `minikern.nospacelock` is the control.

4. **A page fault discarded every translation the hart had.** Each fault ended in `sfence.vma` with no
   address: 240,000 times in one start, each followed by a walk of the page tables for whatever the program
   touched next. A fault now fences its own page (`mmu_flush_tlb_local_page`). A fresh page written costs
   5.3 us where it cost 13.5, under Linux's 5.7; with four threads 31 us where it was 69 (Linux 16).
   `minikern.tlbwhole` is the control. Not done: an unmap or a change of rights still discards everything on
   every hart that runs the process.

Together: a do-nothing call 7.4 to 3.2 us; headless Firefox 7.6 to 6.8 s to navigation and the kernel's time
32 to 24 s; Firefox in RIO's window on the GPU 11.35 to 10.1 s and 41 to 34 s.

With the fourth: headless 6.6 s, Firefox's own time 23 s where it was 26, the kernel's 21 to 23 s.

5. **A hart waking from its idleness took the kernel lock back** only to say it was idle no longer: 1.45
   million takes and 14 s of spinning in five minutes of browser starts. It says so under the scheduler's own
   lock now (`idle_once`); `minikern.idleretake` is the control. The spinning is gone; Firefox's start did not
   move for it (6.65 s), which says the waiting is behind work, not behind idle harts.

6. **File services** (Matt: "filesystem is next to check"), all kept in for every program's sake though a
   browser's start did not move for them (6.5 to 6.7 s):
   - a `pread` of one cached page asked the heap for a zeroed 4 KiB bounce buffer, the heap asked the page
     allocator for a run, and the allocator searched its bitmap from frame 0 every time (2,500 steps). The
     search starts at the lowest word that may have a free frame (`core/pmm.c`, `low`), and reads and writes
     take their bounce buffer from eight kept ones (`filepages.c`). **52.7 to 11.6 us** (Linux 2.6); with four
     threads 221 to 58 us.
   - every path asked of the proc filesystem's table was compared with each of its entries, several times an
     `open`; a path not under `/proc` or `/sys` is now none of them at once (`procfs.c`).
   - a path was copied in from the program a byte at a time, the page tables asked for each byte; now a page
     at a time (`uspace_copy_in_string`). The resolver's scratch is kept like the bounce buffers.
   - together: a file opened and closed **133 to 70 us** (Linux 5), a file asked about **75 to 40 us**
     (Linux 3).

7. **A file's page under the process's lock alone.** The cache's own frame mapped as one more user of it,
   with no kernel lock (`back_a_file_page`): the region holds the file, the frame behind a byte is asked
   with the spread-files table's change count read before and after (`filecache_frame_steady`), the share
   of the frame is the allocator's own lock. 442,000 of them in a few browser starts, the stress and the
   gate clean, a 240 MB file's checksum as before. A file's page mapped and read: **4.2 us where it was 16
   to 72** (Linux 2.1). A windowed start of Firefox 7.75 s where it was 7.9. `minikern.nofilefaults` is the
   control. Still the long way: a window a 2 MiB file page could take, and the store into a private file
   page (two faults: the page read-only, then its copy).

Tried and not kept as a default: a wake telling one idle hart instead of all (`minikern.pokeone`): 6.7 s both
ways.

## What is left, by what the measurements say

One Firefox start (headless, 20 s) takes the kernel lock 850,000 times, holds it 6 to 9 s and **waits for it
7 to 12 s**; it takes 125,000 timer interrupts and 148,000 inter-processor pokes where Linux takes 28,000
interrupts of every kind, and 240,000 page faults (Linux: 200,000).

**There is no single culprit left in the lock, and the lock itself is what is left.** By the place that took
it (`/proc/klocksites`, one start): holds with no tag 1.6 s (41,000 of them, 39 us each), `mmap` 0.5 s,
`openat` 0.6 s, `read` 0.5 s, the timer's interrupts 0.3 s, page faults 0.65 s, `munmap` 0.26 s, `stat`
0.19 s, `write` 0.18 s, and so on down: 7 s held in all, and 7 to 10 s waited for behind it. (The phase table
of the same run, `/proc/klockphases`, says the step after the scheduler's tick has 5.9 s: the site table does
not bear that out, and it is read here as the table's own artefact, not as a finding.) Linux spends 3.3 s in
its kernel on this work with no lock of this kind. So the order is: make what is done under the lock
cheaper (the rows below), and take the commonest work out from under it (file page faults, reads of cached
pages, the idle hart's own turns), which is plan K4.3's next steps and the work of weeks, not of an evening.

| What | Seen | Where |
|---|---|---|
| **Making, replacing and removing a file: still 1.3 ms, and why** (the section below) | a journal transaction costs 267 us, nine tenths of it whole 4 KiB blocks copied and checksummed for a change of a few hundred bytes; every change forgets every remembered name | `core/xfs/xfs_txn.c`, `xfs_logwrite.c`, `xfsmount_forget_names` |
| `open` and `stat` are still 13 times Linux's | nothing stands out any more: the resolver asks of every directory in a path "is this a link?", each question through the mount table, the proc table and the kept names, and the `open` resolves its path three times. It wants one pass that answers from the kept names, not a faster layer | `resolve_path_into`, `core/pathres.c`, `kernel_readlink` |
| Mapping a file works out the file's whole layout again | for the 240 MB library, 1,300 block-map lookups a mapping, some of them waited for from the disk; and the bytes a mapping read are given up when it is dropped | the file cache behind `mmap` (`fdobjects.c`, `filecache.c`) |
| File services were 20 to 35 times Linux's (see 6 above for what is done) | every `open` asks the proc filesystem's table by string compare several times (1,200 compare steps an open) before the disk's own lookup, which has no name cache; a `pread` of one cached page walks the page allocator 2,500 steps; a mapped file page costs 220 extent lookups | `kernel/procfs.c` `find`, `fdobjects_open_path_mode`, the `pread` path, `extents_lookup` |
| Mapping a file and dropping it gets slower the more often it is done | 16 us a page after 500 rounds, 72 us after 3,000 | not found yet |
| What holds the lock now (one headless start, 2027-01-01 evening: taken 533,000 times, held 6.3 s, waited for 8.0 s) | `openat` 0.57 s (2,755 of them, 209 us each), `read` 0.50 s, `mmap` 0.46 s, the timer 0.39 s, the idle harts' turns 0.28 s, instruction page faults 0.24 s, `munmap` 0.23 s, `epoll_pwait` 0.23 s, `write` 0.19 s, `execve` 0.17 s, `newfstatat` 0.16 s (99 us each), `mprotect` 0.15 s; the "no tag" row of `/proc/klocksites` (1.3 s) is every site past the table's 96 | `/proc/klocksites` |
| The timer interrupts and pokes | 12,000 a second during a start; an idle machine takes 2,300 timer interrupts and 3,100 pokes a second | the scheduler's arming and `poke_idle_harts` |
| Idle harts queue for the kernel lock | 6 s of spinning in two minutes of uptime (`idle_lock_retake_cycles`) | the idle loop |
| Idle harts work under the kernel lock | an idle hart still takes it to arm its timer and to zero pages ahead before it waits (no longer when it wakes) | `idle_once` in `kernel/sched.c` |
| Copies on write still under the kernel lock | after 7 above, the faults still declined in a few starts: 153,000 "already mapped" (the store into a page mapped read-only: a copy on write) and 97,000 in a file's region that the new path does not take (a 2 MiB window, a store) | `uspace_break_cow`, `file_region_at`. What the copy needs to go under the process's lock: the new frame and the copy are safe there (the share keeps the old frame); the table entry is the process's own; **the harts that must forget the old page are the trap**: `sched_space_is_elsewhere` is only sure under the kernel lock, and a hart missed reads the old frame after the store (the fault of 2026-12-19). So either every hart is told each time (a firmware call a copy), or which harts have a table loaded is kept so that it can be read without the lock |
| Page faults still under the kernel lock (the counts above say which) | 300,000 declined to 470,000 served without it, over three starts: file pages and copies on write | `uspace_fault_without_the_lock` |
| What every call still pays | about 3,400 cycles in the handler for a call that does nothing: the lock's statistics and tags, the lockless ways asked first, the dispatcher's counts | `arch/riscv/trap.c`, `kernel/klock.c`, `kernel/syscall.c` |
| The GPU's part of a start | 3.3 s more than headless; 11,900 `ioctl`s at 307 us each; "Failed to create EGLConfig for WebRender" in every log | not looked at yet |

## Why a file operation takes milliseconds here and microseconds on Linux (2027-01-01)

Matt: "Why we have ms vs linux microseconds for file operations? Investigate this issue." Measured with
`kbench ... create` (a file made and removed) and the stretch timers of `kernel/kcost.h` (`/proc/kcost`), on the
ordinary kernel.

**It is not the disk.** An operation returns once its transaction is in the log's cache (`settle_later`); the
processor is busy for the whole of it and the kernel lock is held for most.

**1. An `open` that made a file was three transactions.** The file made with a default mode (441 us), then
truncated although it was new and empty (200 us), then given the mode its creator asked for (124 us): three
helpers that each enter the volume, look the path up and commit. Matt: "This should be 1 transaction ... If
there is a power cut in between ... we just created file that do not have mode applied". **Done:**
`xfsmount_make_file` makes it with its mode, empty, in one; an existing file and another filesystem's keep the
old steps. A file made and removed **2.43 ms to 1.29 ms**; made, written, renamed over and removed 6 ms to
1.8 to 2.6 ms.

**2. A transaction is 267 us, and 26 us of it is the operation.** Five blocks on average (a directory's, an
inode cluster's, the allocation group's headers and trees):

| Part of one transaction | us |
|---|---|
| the operation's own work | 26 |
| each block's checksum made again, over the whole 4 KiB (`seal_what_is_owed`) | 51 |
| the five whole blocks copied into the record (`put_buffer`) | 63 |
| the record's checksum, over all 20 KiB (`seal`) | 76 |
| the record into the log's cache (`flush_record`) | 51 |

CRC-32C here is table-driven and runs at some 5 cycles a byte on this core, which has no carry-less multiply:
it cannot be made much faster, so fewer bytes have to go through it. Linux logs **only the byte ranges an
operation changed** (the buffer log format carries a map of 128-byte chunks for exactly that; ours sets every
bit of it) and makes a block's checksum **when the block is written in place**, not at every transaction. With
both, a transaction here would be the 26 us and a few more.

**3. Every change forgets every remembered name.** An exclusive entry into a volume calls
`xfsmount_forget_names`, so the `open` that follows a removal looks its path up through the directories' blocks
again: about 500 us of an `open` that creates, outside the transaction.

**What to do, in order:** (a) a changed range noted with each `bcache_dirty`, and only the chunks that hold it
logged; (b) checksums of blocks at write-back; (c) names forgotten by directory, not all at once. Each is in
code with deep tests (`//kernel:deep`) and replay must still read what is written.

### Done the same evening (Matt's goal: file operations at Linux's latency or under)

| What | How | Gives |
|---|---|---|
| **Only what changed goes into the log** | the transaction keeps each block as the open log last had it (`shadow`, 256 blocks a volume) and logs the 128-byte chunks that differ, each run of them a region, as Linux's buffer items are; a block the log has nothing of is logged whole; the images are forgotten at every checkpoint and for every freed block. Nine chunks in ten are left out (`chunks_spared` in `/proc/kcost`). `minikern.logwhole` is the control | the record's checksum 76 to 13 us, its store 51 to 9 us |
| **`memmove` and `memcmp` in words** | the kernel's own (`lib/kmem.c`): `memmove` went a byte at a time whenever the destination lay higher, overlapping or not, and every block copied into a log record went through it; `memcmp` always did | the record's building 63 to 36 us, with the compare that partial logging added |
| **Names stay kept** | an exclusive hold for a change that is no name (contents, length, mode, owner, times) forgets nothing; the making and the removing of a name forget that name's own entry (`forget_the_name`); a rename, a link, a directory made, a symbolic link still forget all | the lookups after a change found in memory again |
| **A look for who has a file open stops where the open files end** | `writers_of` walked all 2,048 slots of two tables (2 MiB) at every removal | 78 to 1 us |

| `kbench`, a small directory | afternoon | now |
|---|---|---|
| a file made and removed | 2.43 ms | **0.72 ms** |
| made, written, renamed over, removed | 6.0 ms | **1.0 ms** |
| one transaction | 267 us | 145 us |

**`stat` of a path asked before: 2.6 us, under Linux's 3.0** (`kernel/statcache.h`). The kernel's own work for
one `stat` was 28 us (the trap's way in and out 6, the path resolved 12, the attributes read 7) and no trimming
of layers reaches 3. So the answer is kept, by the path as the program wrote it, its follow flag and the
caller's ids, and the next such call is answered on the lock-free short way of `kernel/fastcall.h`: the path
read from the program under the trap's guard, the entry found, its 128 bytes stored. Everything that can change
an answer counts up one number first (`kernel/fschange.h`: an exclusive hold of a volume, a write or truncation
through the page cache, a mount) and an entry stands only while the number is what it was before the answer
was looked for. Only answers from this kernel's XFS are kept. The path is read from the program once, for the
resolving and the keeping both: read twice, a program could have one file's answer kept under another's name.
Checked on the board through an append, a `chmod`, a truncation, a removal, a directory made and removed and a
symbolic link. `minikern.nostatcache` is the control.

**A plain open for reading: 16 us for open and close, was 70** (Linux 5.1). An open spent 43 us finding out
again what the last open of the same path found: the path resolved twice (and once more only to ask whether it
is a `/proc/<pid>/fd/<n>`), then that it is no device, no /proc file and no directory, then whose it is. What
such an open found is kept by the path as the program wrote it (where it led, owner, mode) under the same
count as the `stat` answers; the next one checks the caller's right and makes the descriptor: 2,500 cycles.
What is left is not the open: musl's `open` with O_CLOEXEC is three calls (`openat`, `fcntl`, `close`), and
each costs 3.4 us to get into the kernel and out through its lock.

**A page read: 8.4 us, was 11.8** (Linux 2.6). It was copied twice (into a buffer of the kernel's, then out):
once now, and the copy loops move four words a turn. Of the call's 4,200 cycles 2,600 are the copy itself
(the source is sixteen pages in turn, so it comes from the second-level cache: Linux pays the same).

**Where the rest is: getting in and out.** `kbench door` (a call answered before the lock) is 0.95 us and a
call through the lock 3.4 us, against Linux's 0.22. `/proc/primcost` says why: nothing on the way is slow and
everything costs (cycles: the clock 43, the hart's index 15, the current process 41, a lock tag 48, "has this
thread been ended" 116, the files a call used given back 73, the timer's arming 103), and there are some
eighty such steps to a call. That is the next piece of work, and it is every call's, not only a file's.

**The kernel optimised as one program: every service a third to a half faster, with no line of it changed.**
`/proc/primcost` had the cause in plain sight: which hart this is, which thread, whether the lock is held were
each a call into another file with a frame record, ten to forty cycles, and a system call asks some sixty such
questions. The toolchain now compiles to bitcode and makes the code at the link (`-flto`,
`kernel/toolchain/cc_toolchain_config.bzl`), where they are inlined across files. The same source, on the board:

| ns | Linux 7.3.9 | before | as one program |
|---|---|---|---|
| a call answered before the lock | | 687 | **560** |
| a call that does nothing | 222 | 2,873 | **1,586** |
| a mapping made and dropped | 10,374 | | **9,901** |
| a fresh page written | 5,734 | | **4,579** |
| a file opened and closed | 5,130 | 16,417 | **9,895** |
| a file asked about | 2,980 | 2,682 | **1,958** |
| a page read from a file | 2,604 | 8,587 | **6,079** |

Checked as a kernel whose every function was compiled anew: the power-cut test of the whole kernel under the
emulator (eight cuts under churn, each replayed, `xfs_repair` silent), the debugger's test (break-in, `bt`
naming its calls through the inlined code, a panic, a hung lock), the Go gate, a 235 MiB file copied and
summed, 400 files made, renamed and removed with the live check finding nothing, faultrace, flock, the
kept-paths test, a native window, Firefox (7.3 s to navigation, was 7.6 to 7.8). Before it, by hand:
`smp_hart_index` into its header, the ended-thread question asked without the scheduler's lock, and the door
asking for the call's number before it asks about the thread.

Found on the way and not this work's: `tests/areas/run_on_board.sh` has one failing check ("mapped, and the
policy open") on yesterday's kernel as on today's; and the debugger's `thread` printed the trap entry's cycle
mark as the program's x0 since this morning (its emulator test failed for it; fixed).

**What a create still is, measured after that: 700 us a round, of which 320 are waiting.** The transaction's
figures did not move with the faster code (its time is checksums and copies of 4 KiB blocks: memory, not calls),
and `other_steps` shows three checkpoints of 215 ms in a run of 1.4 s: the flusher writing 2,800 transactions'
log records to the device and then the blocks in place, with the volume held. Linux keeps what changed in
memory and logs each block once, as it is when the log is written. The same here is the next step: no log
record and no checksum at a transaction's end, only the blocks noted; the record made of their final images
when the log is forced or a checkpoint comes.

**The night's batch (2027-01-02): a file made and removed 182 us, was 700; replaced 315, was 1,000.** Linux
on this board, the same binary, XFS on an image in memory: **80 and 141** (`refs/linux-oracle/
2027-01-01-kbench-create-linux-xfs.txt`; tmpfs 23 and 50). So the yardstick is known now, and the distance is
2.3 times where it was nine.

| What | Before | After |
|---|---|---|
| Operations wait for the log together (`xfs_txn.c`): no record and no checksum at each operation's end; the set logged as one transaction, each block once, at a force, a checkpoint, a free, or when large | 145 us a transaction, 2,800 records a checkpoint | 31 flushes for 12,452 operations |
| The page cache's files found through buckets (`pagecache_find` walked 1,024 records, 80 KiB, at every `stat` and every lookup that asks a file's length) | up to 10 us a lookup | a bucket |
| Lookups under an exclusive hold go through the kept names (they walked every directory on the disk: 630 directory entries looked at for one file made and removed under /root) | 14 us a parent | 4 us |
| The last eight path lookups kept with their inodes between two changes (`look_up_lately`) | 23 walks a round | about half from memory |
| A rename of a plain file forgets the two names it changes, not all 4,096 | the open after it 467 us | 20 us |
| A new file's pages and its close named by volume and inode, not looked up by path again | 21 + 12 us | 1 + 2 us |
| The resolver's scratch cleared in words | 2.6 us a path | 0.3 us |
| An open asks "is this a descriptor's path" only of paths that met /proc | a resolution an open | none |
| `area_phys` counted its run a page at a time to the area's end for callers that threw it away (`filecache_frame` at every page fault of a spread file, `map_pages` for every page of an area mapped into the kernel: the 3.8 us a page of 2026-12-29) | up to 60,000 steps | none |

Two instruments changed with it. `/proc/kcost` times by the clock now, not a hart's cycle counter: a stretch
that ended on another hart was the difference of two unrelated counters, and for an evening its averages
misled (an "89 us" path resolution that was 19). `/proc/syscalls` has a fifth column, the cycles of each call
that stayed on one hart.

A thing measured wrongly and put right: the mapped-file line of `kbench ... filemap` alone prints a round of
sixteen pages, not a page. A file page mapped and read is 2.7 us (Linux 1.8), not 44.

**What a create is now** (`/proc/kcost`, us a round of 194): `openat` 99 (the path resolved twice 20, may it
be written 10, the making 39 of which XFS's own work 31, the descriptor and its pages 8), `unlinkat` 65 (path
5, kind 2, permission 9, the removal 33 of which XFS 31, the rest of the descriptor layer 15), `close` 11.
XFS's own two operations are 62 us of it, against Linux's 80 for everything: a free inode is found and given
back through some 190 searches of the inode and free-space trees' blocks, each entry's big-endian fields read
a byte at a time (`last_at_or_below`, `xfs_be16`: 1,000 calls a round). Next, in this order: that; the path
resolved once for an open; permission asked of the lookup already made; and what every call pays to get in
and out (1.6 us against 0.22), which is a quarter of an open-and-close.

**Three smaller things after it (2027-01-02, 01:20), which moved little: 177 and 311.** A tree block is
searched by halving (it was walked entry by entry, up to 500 comparisons a block); on a filesystem with no
free-inode tree the search for a free inode starts where the last ended (it walked the inode tree from its
first record, a tree search a chunk); and a followed path is walked a second time only when its end is a
link. The counting kernel had pointed at the first two with 924 and 192 calls a round, and the counting
kernel overstates what it counts: the root has a free-inode tree, and its tree blocks are small. What the two
XFS operations of a round (29 us each) are made of is still to be timed step by step, on the ordinary kernel.

**Reading one inode was 5,200 cycles, and 4,300 of them were one loop (2027-01-02, 03:00): create 150 us,
replace 255.** The two XFS operations of a round timed step by step on the ordinary kernel: taking an inode
17 us, giving one back 13, and each of the rest 4 to 5, with an inode read in most of them. `xfs_inode_read`
copied the inode's fork a byte at a time, the filesystem's record read again for every byte (`take`, in
xfs_inode.c); it is a word copy now, 1,600 cycles a read. With it:

- `memcpy` between two ends that are not aligned alike moves words (each destination word put together
  from the two source words it lies across): that is what every copy out of a disk structure is.
- An inode, or a group's header sector, changed in a block the waiting operations hold already owes its
  checksum like a whole block does, and pays once when the log is made (`bcache_owe` for up to eight equal
  parts of a block). What lies in the cache meanwhile has a checksum that is not yet made: `xfs_crc_ok`
  knows (`bcache_is_owed`), and a repair or a check, which sum blocks themselves, have the log made first.
- A held block is marked (`bbuf.joined`): every change looked through all the held blocks to find it.

The distance to Linux now: create 150 us against 80, replace 255 against 141. What a round is made of,
as last timed: the two inode-tree updates 30 us, the descriptor layer around them about 60 (lookups by path
that the operation's own lookup has already answered), the three calls' way in and out 5, the rest XFS's.

**The instruments were on the scales (2027-01-02, 03:45): create 129 us, replace 223.** `/proc/kcost`'s
stretches read the clock twice each since the evening, on every system call and a dozen times in a create;
`/proc/syscalls` timed every call. Both are off until asked for now (`echo 1 > /proc/kcost`,
`echo 1 > /proc/syscalls`; the calls are still counted). Measured from one boot to the next the same kernel
gives 128 or 146 us for a create: compare within a boot, or over several.

With it: a copy between the kernel and a program whose buffer is not aligned like the kernel's page moves
words too (`copy_across_words` in uspace.c; it went a byte at a time, 12,000 cycles for a page where the
aligned copy is 2,500), and `tests/userland/copyalign` reads, writes and pipes at every alignment of the
buffer and 22 lengths. That test found a read of no bytes from an empty pipe sleeping until somebody wrote:
it returns 0 now, as on Linux.

Where a page read's 6 us are: the copy itself 2.5 (the kernel's own `memcpy` of a page from sixteen in turn
is 1.4 us: the second-level cache, not the loop), the rest of the call 1.2, and 2.3 getting in and out.

**Freed blocks are kept from the allocator until the log has their freeing (2027-01-02, 04:40).** Logging
at the end of every operation that freed a block was the first answer to "a freed block could be another
file's at once, before the freeing is in the log"; it made every removal of a file with contents a log
record of its own (420 us where a removal of an empty file was 60). Up to 32 freed runs are now kept back
(`xfs_txn_busy`, as Linux keeps its busy extents) and the allocator moves its run past them; when a group
has no other room the log is made there and then and the operation counted as logged in parts. `kbench`'s
two file services free nothing that reached the disk, so their figures did not move: this is for `rm` of
real files. Checked with 200 files of 1 to 40 blocks, every second removed and a new one written, all 200
contents summed: none wrong.

Also in this commit: on this kernel's XFS, `unlink` and `rmdir` no longer look the path up first to ask
what kind of thing it is; the removal says EISDIR or ENOTDIR itself.

**A lock given back woke nobody, through the scheduler, forty times a file (2027-01-02, 05:00): create 115
us, replace 207.** Every block the cache hands out is a take and a give of its device's lock
(`irqwait_device_give`), and every lookup a take and a give of the volume's (`rwlock_give_*`); each give
called the scheduler to wake whoever slept on the lock, which is an entry under the scheduler's lock and a
search of its sleepers, for nobody. (Noted on 2027-01-01 as "94% find nobody" and left.) A taker that has to
wait now counts itself before its last look at the lock, and a give wakes only when the count is not zero.
Four programs replacing files at once finish with the same results as before.

**A name just made, removed or renamed is kept, not forgotten (2027-01-02, 05:25): create 107 us, replace
192.** Whoever held the volume to change one name forgot that name before letting go, so the next question
about it (is it a link, may it be written, which pages are its) went to the directory on the disk: 6 to 8 us
after every file made and every one removed. The holder knows the answer: the new inode for a name it
made, "no such name" for one it removed, both for a rename of a plain file. It writes that into the kept
names instead (`keep_the_name_now`). `/proc/primcost` also times the filesystem's smallest steps now: a
cache block taken and let go 254 cycles (it was 455 to 675 with the wake), an inode read 1,181, a group's
header fetched 522, a path looked up from memory 718.

**A block that is in the cache is handed out without the cache's lock (2027-01-02, 06:15): create 102 us,
replace 185.** Inside taking and giving back an inode, timed step by step, each look into an inode tree was
3.7 us and each change 4 to 4.6, for trees of one block: nearly all of it the fetching of a cached block,
250 to 480 cycles each, half of that the take and the give of the cache's lock around a look-up that never
waits. The lock's port may now promise "idle, and nobody else can come until you wait" (`exclusion_port.idle`;
the kernel's callers hold the kernel lock), and a block that is there is handed out on that promise. The
port still lets the other harts in when the caller has held the kernel lock long, as every take did.

**An open that creates asks the directory's leave inside the create (2027-01-02, 06:25): create 95 us,
replace 175.** It first asked whether the name was there and whether its directory may be written: two
walks of the path, then a third to make the file. The call that makes the file has the directory's inode in
hand and asks then (`xfsmount_make_file` with a `may_add`); a name that is there already goes the old way.
`tests/userland/createperm` holds the answers as root and as nobody (EACCES in a directory it may not write,
let in where it may, ENOENT, EEXIST, EISDIR), Linux the reference.

**Found by that test, and not changed here: on RIO a new file is root's whoever made it.** A file nobody
(uid 65534) creates in a directory everybody may write is owned by uid 0, so its maker cannot open it again
for writing; Linux gives it to its maker. Nothing in tonight's work made or changed that (the kernel before
it answers the same). The test says so in a note and stops its checks there.

**A first write to a new file asked the heap for a page and got a search (2027-01-02, 06:45): replace 161
us; create 94.** The seven bytes `kbench` writes cost 12 us. The page cache's table for a file's first 512
pages is exactly one page, the heap puts a 16-byte header before every block, so the table was a run of two
page frames, and a run is looked for among the low frames, which are soon full of single free ones: 20,000
cycles (`/proc/primcost`: a zeroed 4 KiB block from the heap and back, 21,800 cycles; 64 bytes, 90). Three
changes: the cache's one-page tables are a page frame each (`table_new` in filepages.c); the frame
allocator looks for a run after the last run it found before it starts from the bottom (`run_hint`, the
heap's 4 KiB block now 6,100 cycles); and `kheap_zalloc` zeroes in words.

**Giving one page back looked at 1,024 table entries (2027-01-02, 07:10): replace 149 us; create 93.**
A removed file's pages are dropped by walking its page table: all 512 entries, and all 512 again as the
file's record is let go, 9,000 cycles for a file of one page. The walk stops when the file has no page left
(`drop_from`). And a rename within one directory looks the directory up once, not twice. The trial timing
that found the first is the way to find the next: a few cycle counters in the function, printed by
`/proc/kcost`, on a trial boot, taken out again.

**The bit every `open` sets is set without the kernel lock; the free-inode record is changed where it was
found (2027-01-02, 07:45): open and close 9.0 us, create 91, replace 147.** musl's `open` with O_CLOEXEC is
`openat` and then `fcntl(F_SETFD)`: a trip through the kernel lock to set one bit of the caller's own
descriptor table. F_GETFD and F_SETFD are answered at the door now, under the process's own lock
(`uspace_fcntl_without_the_lock`; `tests/userland/cloexec` checks the bit, two threads flipping neighbours,
and an exec). And taking an inode looked into the free-inode tree twice, once to find a record with a free
inode and once to change it: the cursor is left on the record found (`first_with_free`).

What a transaction still is: the operation 26 us, **each block's whole checksum 49 us**, the compare and the
record 36, the record's pack, checksum and store 23, the blocks let go and kept 12. Next: the blocks'
checksums made when a block is written in place and not at each transaction; then what an `open` and an
`unlink` do around their transaction (about 300 us of the 720 are outside every timer so far: the close, the
descriptor, the page cache's file), and the path resolver.

## The tools

| Tool | What it answers |
|---|---|
| `tests/userland/kbench` | the table above; `kbench <file> <threads> <rounds> <service>` runs one service alone |
| `/proc/pcsamples` (`kernel/pcsample.h`) | where every hart is at each timer interrupt: process, thread, and the mapping and offset of the program counter. Sees programs; blind inside the kernel (interrupts are off there) |
| `/proc/kprof` (`kernel/kprof.h`) | cycles by kernel function, in a kernel built with `-finstrument-functions` (a trial kernel only; it is several times slower and a browser under it brought the board to a stand) |
| `/proc/kcost` (`kernel/kcost.h`) | cycles of named stretches of kernel code on the ordinary kernel: `KCOST(which, expression)` around a call; the filesystem's own steps are timed through its step hook |
| `/proc/trapcost` | cycles of one system call between marks along its way (`echo 173 > /proc/trapcost`), every trap by cause, the clock's counts |
| `/proc/klockphases` after `echo 1 > /proc/klocksites` | the kernel lock's hold time by what the holder was doing |
| `userland/ui/firefox/test/board/launch_timing.sh` | a browser start timed from outside; `RIO_FIREFOX_LAUNCHER` chooses what is started |

Two things the tools taught: a profile taken by the timer charges the kernel's time to the first instruction
after each system call (19% of Firefox's main process sat on one address in the C library: the return from a
call); and a span measured between two marks includes every other program that ran in between.
