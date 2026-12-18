# Features

What this kernel does today, and what it is going to do. Honest about the
difference: nothing is listed as working unless a test proves it, and the test
is named. The phase-by-phase record is `DEVELOPMENT_PROGRESS.md`.

## Proved on a real VisionFive 2

Everything below this section is proved by a test under QEMU. These are
proved on the board itself — a StarFive VisionFive 2 (`VF7110B1`, 8 GiB),
driven over its UART with its power switched by a relay. An emulator agreed
with every one of the mistakes they found.

| On the board | What it took |
|---|---|
| **The whole kernel boots on silicon**, through the board's own OpenSBI | the hart id, the device tree, the memory node and the timer frequency all read rather than assumed: this board's harts are 1–4, **hart 0 is a monitor core with no usable MMU**, its PLIC context is 8, and its timer is 4 MHz where QEMU's is 10 |
| **Four U74 cores running Go**, `NumCPU=4`, **3.3x** on 8 units of work | a lost-increment race in the hart-arrival counter: it was a plain `running++`, and that number reaches user space as `NumCPU`, so the board ran Go on two of its four cores with nothing looking wrong |
| **An SD card**, through the controller the board actually has | the documentation said Cadence SDHCI; the board's tree says `starfive,jh7110-mmc`, a DesignWare MSHC. Two transports now share one copy of the card protocol |
| **XFS mounted from that card, and a stock Go binary loaded off it and run** | `logstart` is an AG-encoded block number — this filesystem's *write* path converted it and its *read* path did not, so the two halves disagreed about where the log was |
| **An NVMe drive in the M.2 slot**: `TS128GMTE110S`, 122 GB, at **334 MB/s** | the board's PCIe is `starfive,jh7110-pcie`, read through the link the firmware trained; a command's data pointer must be page-aligned, which `kzalloc` is not; and a page list raises a transfer's ceiling from 8 KiB to 2 MiB |
| **The SD card at 8.2 MB/s**, against 2.5 when it first worked | one command per transfer rather than per block, and the card's standard 25 MHz rather than a cautious 12.5 — both measured with a benchmark built into the kernel |
| **XFS written as `mkfs.xfs`'s defaults make it** — reverse map, reflink (copy-on-write), b-tree forks and directories, a log that wraps; judged by `xfs_repair` after every change | `test/xfs_write_test.sh` on real `mkfs.xfs` images; on the board, 1,200 names added and removed twice |
| **The FAT boot partition at `/boot`**, read and written — FAT12/16/32 with long names | `test/fat_write_test.sh` (`fsck.fat`, mtools); on the board, a file written there and read back |
| **Its GPT read**, and the first partition presented as a disk | GPT and MBR, with a GPT disk's protective MBR recognised and skipped rather than followed |
| **The kernel's own UART**, taking the console over from the firmware | a 16550's registers are not always one byte apart: this one has `reg-shift = 2` and `reg-io-width = 4`, and getting it wrong is *garbling*, not silence |
| **A GPIO level crossing a physical wire**: driven on pin 60, read on pin 63 | the operator's jumper. It immediately showed what a loopback cannot: the other pin could not be driven at all, because the driver did not then select a pad's function (`gpio_jh7110_set_function` now routes a peripheral signal on the sys controller — used for HDMI's DDC; general pinmux is ROADMAP §4) |
| **Both pin controllers clocked**, including the always-on one | a clock index belongs to a generator, not to a SoC — and the right numbers are in each node's own `clocks` property |

What is **not** done on the board is in `ROADMAP.md`, the only list of it.

## Working now

| Feature | Proved by |
|---|---|
| Boots as an SBI payload in S-mode, on QEMU's `virt` under real OpenSBI | `boot_qemu_test` |
| Takes its hart id and device tree from the firmware, and **never assumes it is hart 0** | `boot_qemu_test` (the hart id is in the banner) |
| Probes which SBI extensions the firmware implements rather than assuming them | `boot_qemu_test` |
| Reads the device tree: memory, the kernel command line | `boot_qemu_test`, `bootinfo_test`, `fdt_test` |
| Memory nodes of **any size**, including an 8 GiB board's two-cell values | `bootinfo_test`, `fdt_test` |
| Powers the machine off through SBI, so a test ends by the machine exiting | `boot_qemu_test` |
| One trap vector: exceptions and interrupts, with a frame whose layout the assembly and the C are asserted to agree on | `selftest_qemu_test` |
| Deliberate faults taken and survived — illegal instruction, load, store, breakpoint — each checked for the **right cause and the right faulting address** | `selftest_qemu_test` |
| **Sv39 paging**, with the kernel identity-mapped: text read-execute, everything else read-write | `pgtable_test` (10 cases, on the host), `selftest_qemu_test` |
| The kernel's own text is **not writable**, and that is proved by trying | `selftest_qemu_test` (`rotext`) |
| Large pages where they fit: a 1 GiB identity map costs 3 table pages | `pgtable_test` |
| **Finds devices in the device tree by `compatible` string** and maps their registers — the pattern every driver uses | `fdt_test`, `boot_qemu_test` |
| Its own **16550 UART**, found that way, taking the console over from SBI | `boot_qemu_test` |
| **A frame allocator and a kernel heap** over the memory the tree describes, with the kernel, the tree and the page tables reserved | `pmm_test`, `boot_qemu_test` |
| **8 GiB of RAM**, read and tracked: 2 Mi frames | `boot_qemu_test` (an `-m 8G` boot), `pmm_test` (frames at 9 GiB) |
| **Interrupts** through the PLIC, with each hart's *context* resolved from the tree rather than assumed to be its hart id | `boot_qemu_test` |
| **A tick** through SBI's timer, keeping time: 50 ticks in 499 ms at 100 Hz | `boot_qemu_test` |
| **Go's `net` package, unchanged** — UDP round trip, TCP connect/accept/half-close, a 64 KiB bulk transfer byte for byte, with zero resets | `netgo_qemu_test` |
| **Descriptors**: a real table with per-object operations, and a **real `epoll`** that reports readiness rather than nothing | `netgo_qemu_test` |
| **Checked user copies**: a syscall validates a user pointer instead of dereferencing it, so a bad one is `EFAULT` rather than a kernel fault | `netgo_qemu_test` |
| **Signals**: `rt_sigaction`, masks and a per-thread alternate stack, delivery with a real frame, a kernel-supplied return trampoline — so a nil pointer dereference is a **recoverable Go panic** | `go_qemu_test`, `smp_qemu_test` |
| **Floating-point state** saved per thread and per signal frame | `go_qemu_test` |
| **Networking**: Ethernet, ARP, IPv4, ICMP, UDP, DHCP and TCP over virtio-net — a lease, a gateway that answers, and a datagram echoed back through the adapter | `net_qemu_test`, `net_test`, `tcp_test`, `tcp_hostile_test` |
| **TLB maintenance across harts** — the firmware's cross-hart fence on every mapping *removed*, local-only on every mapping added, with a spurious fault retried | `go_qemu_test` under load |
| **Built for the JH7110**: `-mcpu=sifive-u74` (exactly `rv64gc` + the U74 scheduling model, verified), and per-hart data padded to the U74's 64-byte cache line | unverifiable under an emulator that models no caches |
| **Four harts, all running user threads** — enumerated from the device tree (ids are not positions), started through the firmware's hart-state interface, scheduled behind one kernel lock; `GOMAXPROCS=4`, 1.6x on 8 units of work | `smp_qemu_test` |
| **A stock gc Go binary runs unchanged** — `go1.25.5` for `linux/riscv64`, off a filesystem: goroutines, a contended mutex, channels, the garbage collector, sleeps, panic/recover | `go_qemu_test` |
| **Threads**: `clone`, a run queue, preemption on the tick, a kernel stack each | `go_qemu_test` |
| **Futexes**: wait and wake, with timeouts | `go_qemu_test` |
| **Memory syscalls**: `brk`, `mmap` with unbacked `PROT_NONE` reservations and honoured hints, `munmap` (which forgets the range, so a touch of returned memory faults), `mprotect` | `go_qemu_test` |
| **Demand paging**: a mapping costs its pages when they are *touched*, with the rights coming from the region record — 1,545 pages on first touch in a Go run on the board | `init_qemu_test`, `minikern.init=1` on the board |
| **The `mmap` flags, each honoured, vacuous or refused** — `MAP_POPULATE`/`MAP_LOCKED` back up front, `MAP_FIXED_NOREPLACE` refuses a collision instead of destroying it, and `MAP_SHARED`/`MAP_HUGETLB`/`MAP_GROWSDOWN` are refused rather than accepted and not delivered | `minikern.mapflags=1` on the board, exit status 127 |
| **A process ends even with a thread mid-flight on another hart** — the siblings are interrupted, and the address space is not touched until every one has left its hart | `minikern.endsib=1` on the board, exit status 5 |
| **`^Z` from the keyboard stops a job** — the terminal raises `SIGTSTP` on the foreground group, and the four stop signals stop a process rather than killing it when nothing has claimed them | `minikern.tstp=1` with the harness typing the key: 7, against 174 without it |
| **A file, opened by name and mapped** — `openat` of a regular file (mode checked against the caller's identity), `read`, and `mmap` of it filling each page at its first touch, with the mapping holding its own reference so closing the descriptor changes nothing | `minikern.filemap=1` on the board, exit status 63 |
| **Swap, as a file** — `/swapfile`'s own blocks resolved once and written raw, so no filesystem write path is needed; a page out leaves its slot in the page table entry and the next fault reads it back; `swapon`/`swapoff` are root's, and it is off unless asked | `minikern.swap=…` + `minikern.swapout=1` on the board: exit 0, 16 out and 16 back |
| **Huge pages for user space** — `MAP_HUGETLB` gives 2 MiB pages, one table entry each, placed on a 2 MiB boundary, copied whole at `fork`, and falling back to 4 KiB when no contiguous block is free | `minikern.huge=1` on the board, exit status 127 and 4 huge pages |
| **`mremap`**: grow in place, grow by moving (`MREMAP_MAYMOVE`), shrink, and a caller-chosen destination — **copying nothing**, since the frames that exist are re-pointed and the holes stay holes | `minikern.mremap=1` on the board, exit status 63 |
| **A real program off the filesystem**: `/init` read from XFS on NVMe, ELF64-loaded, started with `argc`/`argv`/`envp`/`auxv`, run to completion | `init_qemu_test` |
| **The init program named on the command line**: `minikern.initpath=/abs/path` runs another program than `/sbin/init` (absolute, no `..`, under 128 bytes; anything else is refused with a line and `/sbin/init` runs) — a recovery lever after a bad init deploy (`/sbin/init.prev-<date>`) | `cmdline_test` (sound and refused paths; `minikern.initpath` is not `minikern.init`); not yet on the board |
| **Init at `/sbin/init`, as on Linux** (2026-12-15): the board kernel runs `/sbin/init`, and `/init` only when `/sbin/init` cannot be read and no path was named, so an older card still boots | `cmdline_test` (default path); board: boots on `/sbin/init` with `/init` removed, all four services up. The `/init` fallback is not exercised on the board |
| **A zero-length `write` succeeds with 0**, as on Linux, whatever the descriptor (2026-12-15); a pipe answered it `EAGAIN` | board: `head` and `tail` to an SSH pipe at the end of their input |
| **Ping sockets**, `socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP)` as on Linux: the kernel writes the echo identifier (random per socket) and the checksum, sends only echo requests, refuses broadcast and multicast, and gives each socket only its own replies (2026-12-15) | `net_test` (identifier, refusals, table full, loopback); board: QuokkaOS `ping`, and `netos_board_test` 12/12 |
| **Ping sockets over IPv6, and the TTL** (2026-12-15): `socket(AF_INET6, SOCK_DGRAM, IPPROTO_ICMPV6)` pings the link (echo 128/129, the same identifier table, multicast refused); each reply keeps the TTL or hop limit it arrived with, and `recvmsg` returns it as an `IP_TTL`/`IPV6_HOPLIMIT` control message under `IP_RECVTTL`/`IPV6_RECVHOPLIMIT` (`MSG_CTRUNC` when the buffer is short) | `net_test` (TTL on the wire and on loopback), `ipv6_test` (`test_ping6_socket_*`); board: `ping -6 fe80::…%eth0`, `ping` printing `ttl=64` |
| **Socket inode numbers** (2026-12-15): every socket gets one (`sock_alloc`), shown in `/proc/net/{tcp,tcp6,udp,udp6}`'s inode column, and `/proc/<pid>/ps/sockets` lists a process's — what `netstat -p` matches (Linux's `/proc/<pid>/fd` links are not here) | board: `netos_board_test` (`TestSocketOwnersFindThisProcess`), `netstat -tlnp` naming sshd, qmcd, statsd |
| **The network changed through netlink** (2026-12-15): `RTM_NEWADDR`/`RTM_DELADDR` set or remove eth0's IPv4 address (DHCP stops), `RTM_NEWROUTE`/`RTM_DELROUTE` the default gateway and the route table (`NLM_F_EXCL`, `NLM_F_REPLACE`, `NLM_F_ACK`); `CAP_NET_ADMIN` required, anything it cannot express is `EOPNOTSUPP`, a gateway off the subnet `ENETUNREACH` | `netlink_change_test` (in `:cve`: lengths that lie, attributes past the end), `route_test` (`net_set_address`, `net_set_gateway`); board: `netos_board_test` with `NETOS_CHANGE=1`, `route add`/`del` |
| **`sethostname`** (2026-12-15): the machine's name is settable (CAP_SYS_ADMIN, up to 64 bytes, no NUL) and `uname`'s nodename reports it; QuokkaOS's `hostname` service sets it from `/etc/hostname` at boot | `utsname_test`; board: `minikern.hostile` case 8 (a name read from kernel text, a length of 65), `hostname` |
| **`/proc/net/{dev,arp,tcp,tcp6,udp,udp6}`** in Linux's formats, and byte counters for eth0 and lo (2026-12-15) | `net_test` (`test_byte_counters`); board: `ifconfig`, `netstat`, `arp` against the host's view |
| **Socket timeouts and netlink addresses as Linux lays them out** (2026-12-15): `SO_RCVTIMEO`/`SO_SNDTIMEO` take the LP64 timeval (out-of-range microseconds EDOM), netlink `getsockname` is a `sockaddr_nl`, and the link and address dumps carry BROADCAST/MULTICAST and the IPv6 link-local address | board: `netos_board_test` (`TestCVESocketTimeoutIsHonouredAndChecked`, `TestCVENetlinkNameIsANetlinkAddress`) |
| **An ELF64 loader** that refuses what it cannot run — 32-bit, wrong architecture, dynamically linked, headers that contradict the file | `elf_test` |
| **Scripts run as their interpreter** (`#!/path [arg]`, Linux's `binfmt_script`): `execve` of a script runs `interp [arg] script argv[1..]`, nested up to four interpreters (then `ELOOP`), the line bounded to 256 bytes and refused unterminated, with a NUL, or naming a relative interpreter — so `/etc/init.d/sshd status` runs `/sbin/openrc-run` | `shebang_test`, `shebang_cve_test` (guard-page inputs), the board (2026-12-15) |
| **`execve` passes the caller's environment** (`envp`), packed with the arguments into one 32 KiB pool (Linux counts both against one limit; one argument may use all of it, up to 32 arguments and 256 variables). Until 2026-12-15 every program got the kernel's `HOME=/ PATH=/` whatever its parent set, and each argument had a 128-byte slot, so any `sh -c` over ~125 characters failed `ENAMETOOLONG`; the fixed default is now only for what the kernel starts itself | `ustack_test` (200 variables, the 64-bit layout), the board (`PATH` from sshd, an exported variable in a child, a 2,000-character command) |
| **Blocking reads wait as Linux's do** — until data, the far end closing, or a signal (`EINTR`); they gave up after 30 s with `EAGAIN`, which Go takes as an error, so every idle SSH session ended after 30 s | the board (sessions idle 42 s, terminal and pipe) |
| **The last symbolic link of a path is followed** where Linux follows it: `execve` (and a script's interpreter), `open` without `O_NOFOLLOW`, `stat` without `AT_SYMLINK_NOFOLLOW`, `access`, `chdir` (`path_resolve_follow`, 40 links at most, then `ELOOP`). Only links before the last component were followed, so `exec` of `/bin/nano -> nanog` read four bytes of link text and answered ENOEXEC | `pathres_test`, the board (`nano file`, a link to `/bin/sh` with `-c`) |
| **Pseudo-terminals** (`/dev/ptmx`, `/dev/pts/N`; `kernel/pty.c`): the console's line discipline per pair (canonical and raw, echo, ^C/^Z to the foreground group, `VSUSP` 0 honoured), `TIOCGPTN`/`TIOCSPTLCK` (a slave starts locked; root or the master's owner may open it), `TCGETS`/`TCSETS*`, `TIOCGWINSZ`/`TIOCSWINSZ`, `TIOCSCTTY`/`TIOCGPGRP`/`TIOCSPGRP`, `/dev/tty` for a session a pty controls; closing the master hangs the session up (`SIGHUP`, end of file), the last slave close makes the master read `EIO`. Not done: `SIGWINCH`, VMIN > 1 / VTIME (refused) | `tty_test`, the board over sshd (TAB completion, ^C, `top`'s raw mode, 10-min login loop) |
| **Load average and per-process CPU time**: `/proc/loadavg` is Linux's 1/5/15-minute exponential average of runnable user threads, sampled every 5 s (caught up on read when dynamic ticks ran no beat), with runnable/total threads — it printed `0.00` and the number of harts; `/proc/ps/by-pid/N/cpu_ns` is user-mode time (kernel time is not charged per process) | `loadavg_test`, the board (`uptime`, `top`) |
| **User mode**: a process in its own address space, making syscalls, resumed after each — and a user fault that ends the process while the kernel carries on | `user_qemu_test` |
| **XFS on a real device** — mounted off NVMe, directory listed, file contents read; and every feature it does not understand refused | `xfs_qemu_test`, `xfs_test` |
| **A block-size adapter**: a filesystem's 4 KiB blocks over a controller's 512-byte sectors | `blockscale_test` |
| Built with **`-mcpu=sifive-u74`**: the JH7110's own core and pipeline, not a generic RV64GC | the whole suite runs on it |
| **GPIO** on both JH7110 pin controllers: found, mapped, **clocked and brought out of reset** (both confirmed by reading back), with the pin-to-register arithmetic proved — a *byte* per pin, not a bit | `gpio_jh7110_test` |
| **Clocks and resets** through the JH7110's generators, found by `compatible`, with every enable and release confirmed rather than assumed | `crg_jh7110_test` |
| **An SD card** over two host controllers — SDHCI and the JH7110's DesignWare MSHC — sharing one copy of the card protocol: powered up, addressed, sized, read and written | `disk_qemu_test`, `sdcard_test`, and a real card on the board |
| **NVMe over PCIe** — the M.2 slot: the bus walked, the controller identified, read and written | `disk_qemu_test`, and a real drive on the board |
| **A PCIe bus walker** that follows bridges rather than sweeping bus numbers, and keeps a BAR the firmware placed | `disk_qemu_test`, and two real controllers on the board |
| **Partition tables**, GPT and MBR, with a GPT disk's protective MBR skipped rather than followed | `partition_test`, and a real GPT drive on the board |
| **A real block device** over virtio, with the carried-over buffer cache on top — written, read back, and the image byte-for-byte unchanged | `disk_qemu_test`, `bcache_test` |
| A printf-style formatter, command-line parsing, CRC-32C, SHA-256, SHA-512, Ed25519 verification | host tests, carried over |

## Carried over, not yet wired up

These came from the ARM kernel and depend on no architecture, so they are
already in the tree and already have host tests. They are listed separately
because *present* is not *working*: each needs the kernel services beneath it.

IPv4 with ARP, ICMP, UDP and TCP · IPv6 on the link (ND, ICMPv6 echo, UDP, TCP) and dual-stack `AF_INET6` sockets · DHCP · the MKNB netboot protocol with
Ed25519-verified offers · XFS (mount, read, logged writes, create, remove,
grow; targeted repair of bad inodes, dead directory entries, orphans and link
counts, a bad regular file's data recovered from the reverse map into
`/lost+found/<ino>.recovered`, a damaged group's AGF, AGI, free list and all six
trees rebuilt from what owns its blocks — chunks and a lost reverse-map root
found by scanning the group, a dead file still recovered from that map —, a
check-only report naming each failed field and what overwrote it, and the
repair run at boot by policy (`minikern.xfs_repair`, `/boot/cmdline.txt`) —
host-judged by `xfs_repair -n`, ROADMAP §3 R1–R6; not yet run on the board;
one sleeping reader/writer lock over every XFS volume, taken at every kernel
entry, readers together and writers alone (L1), and the boot check run live on
a mounted volume by `xfscheck` through `XFSCHECK`, writing nothing, readers
going on beside it — host-judged against the boot check on every damaged image,
ROADMAP §3 L1–L2; not yet run on the board; and the repair run live, `xfscheck -repair` through
`XFSREPAIR`, every read served while it runs and writers waiting, each changed
directory locked for its change — host-judged on every damage step, §3 L3 B1) · a network block device client · a buffer cache · the VMA tree · an
ELF loader · a ustar reader.

## What is missing, and what is planned

**`ROADMAP.md` is the only list**, with sizes, reasons, and the things this
kernel deliberately does not do.

There used to be a summary of it here, and it is worth saying why it is gone
rather than just deleting it: it drifted. It still listed `fork` and modern
XFS as *planned* after both had shipped and been proved on the board, because
a second copy of a list is a second thing to remember to update, and the one
that is not the owner is the one that gets forgotten. A reader who found the
two copies disagreeing had no way to tell which was current.
