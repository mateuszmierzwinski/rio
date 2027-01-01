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
| a file asked about (`stat`) | 2,980 | 74,926 | 78,721 | 26 |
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
| **Making, replacing and removing a file: 2.3 to 6 ms each** | `kbench ... create`: a file made and removed 2.3 ms in a small directory, 3.4 to 5.2 ms in one of 780 entries; made, written, renamed over and removed 6 ms. It is not the disk (an operation returns once its transaction is in the log, `settle_later`): the kernel lock is **held 1.3 ms** of each, the processor busy throughout. Linux does these in tens of microseconds. The kernel's own list of slow opens had 764 of them adding up to 14.4 s after a few browser starts, the longest 2.7 s. By the counting kernel, an operation is: about 100 KB put through CRC-32C in 8-byte steps (`fold_eight` 12,600 times, `seal` 8,200, `crc32c` 4,500), whole 4 KiB blocks copied for the log (`memmove`, `memcpy` 470 times), the block cache asking the scheduler to wake sleepers at every block it lets go (`sleep_port_wake_all` 800 times an operation, each taking the scheduler's lock, and 94% of all such wakes find nobody asleep: 1.38 of 1.46 million), the cache's choice of a block to give up (`victim`), and `fdobjects_unlink` walking every open file. Next: phase times on the ordinary kernel (the counting one overstates whatever calls many small functions), then the checksum over whole blocks at once, only the changed part of a block logged, and a wake that looks before it locks | `core/xfs/xfs_txn.c`, `xfs_logwrite.c`, `lib/crc32c.c`, `kernel/irqwait.c`, `sched_wake_on`, `fdobjects_unlink` |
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

## The tools

| Tool | What it answers |
|---|---|
| `tests/userland/kbench` | the table above; `kbench <file> <threads> <rounds> <service>` runs one service alone |
| `/proc/pcsamples` (`kernel/pcsample.h`) | where every hart is at each timer interrupt: process, thread, and the mapping and offset of the program counter. Sees programs; blind inside the kernel (interrupts are off there) |
| `/proc/kprof` (`kernel/kprof.h`) | cycles by kernel function, in a kernel built with `-finstrument-functions` (a trial kernel only; it is several times slower and a browser under it brought the board to a stand) |
| `/proc/trapcost` | cycles of one system call between marks along its way (`echo 173 > /proc/trapcost`), every trap by cause, the clock's counts |
| `/proc/klockphases` after `echo 1 > /proc/klocksites` | the kernel lock's hold time by what the holder was doing |
| `userland/ui/firefox/test/board/launch_timing.sh` | a browser start timed from outside; `RIO_FIREFOX_LAUNCHER` chooses what is started |

Two things the tools taught: a profile taken by the timer charges the kernel's time to the first instruction
after each system call (19% of Firefox's main process sat on one address in the C library: the return from a
call); and a span measured between two marks includes every other program that ran in between.
