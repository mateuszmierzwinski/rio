# CLAUDE.md — minikern (RISC-V)

> Project ruleset and record for minikern on the StarFive JH7110. Defers to RIO's root `CLAUDE.md`
> (normative; the `$MONOREPO` rules, carried over) and `ORG.md`; overrides them only where §2 says so. Plan and history:
> `docs/DEVELOPMENT_PROGRESS.md`, `docs/ROADMAP.md`. When code and this file disagree, fix this file
> in the same change.

---

## 0. Goal

**A from-scratch kernel that copies no Linux code but implements Linux's syscall interface, so stock
Go binaries run unchanged — on the JH7110 (VisionFive 2).** "Linux-like" means ABI-compatible: generic
`asm-generic/unistd` numbers, calling convention, user-visible struct layouts, process start state and
errno values. Nothing from the Linux tree is copied. Where a datasheet and another implementation
disagree, the datasheet and a measurement decide. Successor to `arm_minikern` (32-bit H3).

---

## 1. Status

| Phase | State |
|---|---|
| P0 Boot | **Done.** OpenSBI enters S-mode (hart id `a0`, tree `a1`); traps, Sv39, own 16550, 8 GiB of frames, PLIC, tick. |
| P1 Memory/processes | **Done; kernel now runs only in the top half** (linked at `0xffffffc000200000`). Frames, heap, scheduler, futexes, demand paging, `mremap` by moving frames, `MAP_HUGETLB` 2 MiB pages, file-backed mappings. Step C done: a process's table carries only the kernel's top half (`minikern.lowmap` is the control). |
| P2 Syscalls | **Done to the goal.** ELF64, signals (nil deref = recoverable Go panic), stock gc `linux/riscv64` binaries unchanged; `#!` scripts run as their interpreter (`core/shebang.c`); `envp` passed (until 2026-12-15 every program got `HOME=/ PATH=/`); pseudo-terminals (`kernel/pty.c`); `fork` with COW (`give_every_mapped_page` on by default, `minikern.noforkleaves` is the control), pgrp/sessions, ctty, users, rlimits. |
| P3 SMP | **Done, measured on silicon.** Harts from the tree via SBI HSM, one kernel lock, per-hart state; Go 3.6x on 8 units on four U74s. |
| P8 Preemption | **Dynamic ticks, on by default.** One-shot deadlines, pokes, ownerless housekeeping beat; 3 timer IRQs vs 1,504 for 15 s busy. Record: `docs/PREEMPTION_MODEL.md`, `docs/BENCHMARKS.md`. Not built: lazy FP. A removed mapping is fenced only on the harts that have the table loaded (2026-12-21; `minikern.tlbeveryone` is the control). |
| P4 Storage | **Done on the board.** virtio-blk, NVMe, SD (SDHCI for QEMU, DesignWare `dwmmc.c` for the board, shared `sdcard.c`); GPT/MBR; XFS v4+v5 read/write, quotas, realtime, external log; label automount (`ROOT` at `/`, others `/volumes/<label>`); dirty log → checked, mounted read-only. |
| P7 Sockets | **Done for UDP/TCP.** Real `epoll`, checked user copies; Go's `net` works unchanged. |
| P5 Network | **Done** over virtio-net and the board's GMAC (DHCP lease + DNS answer on silicon); IPv4/TCP stack carried over from ARM. |
| P9 Display | **VFB and HDMI scanout on silicon (2026-10-31)**, ROADMAP §10, `docs/DISPLAY.md`. `/dev/fb0` (`minikern.vfb=WxH`): fbdev `ioctl`s, `MAP_SHARED` of the device's own frames (`file_ops.map_page`, `VMA_SHARED`: shared on `fork`, never swapped); musl programs (`musl_binary`). `minikern.hdmi=1920x1080\|1280x720`: VOUT domain, clocks, Innosilicon TX PLLs, DC8200 primary plane, 60 frames/s counted by vsync, L2 flushed 10×/s. **Since 2026-12-20 (E2.5, E2.11) the display is on by default** (1920x1080;
`minikern.hdmi=off` turns it off), the pixel clock is the transmitter's PLL (59.999–60.000 Hz; `minikern.hdmiclk=divider` is the old
62.06 Hz control), and without a monitor the hardware is frozen — controller stopped, pixel clocks gated, transmitter down — while the
virtual output stands in (2026-12-26, below), until the hot-plug
line says one came (`minikern.hdmicycle=N` proves freeze and thaw; `/proc/display` says the state). A monitor (Acer HA220Q) is plugged in;
**a picture on it is not yet confirmed by eye.** |
| P6 Board hardware | Clocks, resets, both pin controllers, GPIO driven and read through jumper wires, own UART. Temperature sensor (`sfctemp`, `/proc/thermal`) and frequency scaling work; the governor runs on the sensor (thermal by default, `minikern.governor=ondemand`); **voltage scaling waits for a PMIC register map** (ROADMAP §4). |

Open watch item: `minikern.endsib` is intermittent — 3 hangs in 5 boots on 2026-10-29 (a spinning sibling never left its
hart), then 26 passes in a row on four builds. A hang now prints `trap: hart index …` for the hart that would not leave.
ARM tree removed: github.com/mateuszmierzwinski/arm_minikern `v1.0.0` or `git show e7c6425d5:src/c/experiments/minikern/...`.

---

## 2. Deviations from the master ruleset

| Master rule | Here |
|---|---|
| Hexagonal architecture | Applies: `src/core` includes nothing from `arch/` or `board/`. `src/board/jh7110/main.c` is the composition root. |
| `interfaces.go` (7.4) | `core/ports.h` holds every port: a struct of function pointers plus `self`. |
| `errors.go` (8.3) | `core/errno.h`, Linux errno values, because they return to user space as `-errno`. |
| Function length (11) | Applies in full: 25 code lines, 27 tolerated, 30 only with the named test in the doc comment. |
| gomock (17) | N/A for C: a test passes a fake port struct; harness is `test/ktest.h`. |
| Sonar (24) | SonarQube's community edition has no C analyser, so **Binnacle is the gate** (RIO Rule 24): `./gen_binnacle.sh kernel` (`rio.kernel`). Baseline 2026-12-18: 65,411 lines, 0 bugs, 0 vulnerabilities, 0 hotspots, gate OK, and 14 minor `starlark:BN9002` (unsorted lists in `BUILD`). Those 14 predate RIO and are **kept on purpose**: sorting a `srcs` or `deps` list can change link order, which a kernel image may depend on, for a style gain. New lists are written sorted. |
| No Python | The board harness (`test/hil/*.py`, pyserial) is an external instrument like `sonar-scanner`; nothing built or tested depends on it, and shell prompt-waiting with guessed delays loses commands. |
| Static analysis (Sonar's place) | `//:analysis` (`clang_tidy_test`, `clang_analyze_test`, `cppcheck_test`), tagged `manual` because they need host tools; the gate is zero findings, noise excluded in the script with a reason. `cppcheck` is not installed, so its target fails rather than skips. |
| CVE suite (25) | Host adversarial tests for the untrusted parsers (device tree, XFS, partition table, ELF, EDID, `/boot/cmdline.txt`) as `//:cve`; syscall arguments via `minikern.hostile=1` on the board, whose exit bitmask of *accepted* hostile args must be 0. |
| Security posture (29) | The master's script is Go-only; the C equivalent is `//:analysis`, a Bazel gate because a script re-running `bazel test //...` resolved to the whole monorepo. `gitleaks` runs from the root; its 28 reviewed false positives are pinned by fingerprint in `.gitleaksignore`. |
| JH7110 tuning | `-mcpu=sifive-u74` (exactly `rv64gc`, verified with `-print-enabled-extensions`); 64-byte cache line in `arch/riscv/cache.h`, per-hart data and lock counters padded to it. |
| Kernel network scope | **Transport-level only.** The kernel speaks IPv4/UDP/TCP and fixed framings over them (netfs = TCP + protobuf, netboot = MKNB). HTTP, HTTP/2, gRPC and TLS are application protocols and live in user space; a gRPC client was built and removed for this reason (2026-10-29). |
| Toolchain | clang, not gcc: no riscv64 cross-gcc is installable without root (§4). **The kernel: no libc, no third-party code.** User space may link third-party C (operator decision 2026-10-31, so that GL — own or Mesa — can be built): musl 1.2.5 and the compiler-rt binary128 routines, vendored unpatched under `third_party/c/` and linked by `musl_binary`. **GL and further C-stack work scrapped for now (operator, 2026-11-01)**; what exists stays for `fbtest`/`fbdemo`. |

---

## 3. The hardware — measured facts

Measured on the board (`docs/hardware-first-boot.log`); a documented value not listed here is unverified.

| Fact | Value |
|---|---|
| Board | `VF7110B1-2318-D008E000`, production VisionFive 2, 8 GiB, U-Boot 2025.04 |
| DRAM / load | 8192 MiB at `0x4000_0000` (2-cell node); image loaded at `0x4020_0000` (LMA); kernel VMA `0xffffffc000200000`. QEMU loads at `0x8020_0000` |
| Harts | 5 in tree; **hart 0 = S7 monitor, no MMU, skipped**; 1–4 are U74s; boot hart varies (seen 4, 1, 2) |
| PLIC | context = position in `interrupts-extended`, never the hart id: U74 S-mode contexts 2, 4, 6, 8 (QEMU hart 0 → 1) |
| Timer | **4 MHz** (QEMU 10 MHz), from `timebase-frequency`. No RTC: epoch from `minikern.time=<unix s>` (harness fills it) |
| SBI | timer, HSM, reset, debug console |
| U74 MMU | does **not** set A/D in hardware — faults for software to set them; 5–7 spurious page faults per Go run are normal |
| UART | 16550, **`reg-shift = 2`, `reg-io-width = 4`** (from the tree) |
| Clocks/resets | syscrg `0x1302_0000`, aoncrg `0x1700_0000`; index comes from the node's own `clocks`/`resets`. Some clocks are inverters (bit 30 polarity, no gate) |
| Pin controllers | `pinctrl@13040000` (sys), `pinctrl@17020000` (aon); **32-bit accesses only** — `DOUT`/`DOEN` are RMW of the word |
| SD | `starfive,jh7110-mmc` = **DesignWare MSHC** at `mmc@16020000` (not Cadence SDHCI); `mmc@16010000` eMMC usually empty. 4-bit, 50 MHz high speed (CMD6), card read threshold on |
| PCIe | `starfive,jh7110-pcie`, two controllers (VL805 USB 3 behind one, M.2 behind the other); firmware-trained link and BARs kept. Absent reads 0, not all-ones; unrouted bus = no completer = hang; only bus 0 has slots; `ranges` space code is the low 2 bits (`0x82`, `0xc3` seen) |
| NVMe | `126f:2263` TS128GMTE110S, 122103 MiB, behind `pcie@9c0000000`. GPT since 2026-12-18 (`docs/gpu/oracle-disk.md`): `p1` FAT `BOOT` 512 MiB, `p2` XFS `ROOT` 64 GiB (minikern), `p3` ext4 `LINUX` 54.7 GiB (the Linux oracle; minikern leaves it alone) |
| GMAC | `ethernet@16030000`/`@16040000`, `snps,dwmac-5.20` (`version@0x110 = 0x4152`) → dwmac4 map, MDIO `0x200/0x204`; **cable in `@16040000`**. PHY Motorcomm **YT8531** (`0x4f51e91b`) at MDIO 0 and 1, `rgmii-id` |
| GMAC clocks/resets | GMAC0: aoncrg 3, 2, 6 + syscrg 109, 111; GMAC1: syscrg 98, 97, 102, 106, 107. Resets aoncrg 0, 1 / syscrg 66, 67 |
| Throughput | NVMe 337 MB/s from 64 KiB to 1 MiB reads (230 at 4 KiB) — the PCIe link, gen2 ×1, 128 B payload, is the ceiling; MDTS 256 KiB; SD 16.2 MB/s (high speed, 50 MHz); Go 3.6x on 8 units (88 → 24 ms) |
| Display (VOUT) | Off at kernel entry; PMU `0x17030000` powers it (`domains on` 0x03 → 0x13). DC8200 at `0x2940_0000` reads revision **0x5720**, model **0x8200**, customer **0x30E** once VOUT clocks/resets are released; Innosilicon TX at `0x2959_0000`, both PLLs lock for 1080p and 720p from a 24 MHz reference. PMIC `0x11` = `0xff`: HDMI 1.8 V/0.9 V rails already on. Pixel clock: the voutcrg divider of PLL2 (mux 0) gives **62.060 Hz**, because PLL2 runs at 1228.8 MHz, not the 1188 it was written for;
the transmitter's own PLL (voutcrg `0x1C` mux 1, switched with the gate closed once the PLLs lock) gives **59.999–60.000 Hz** at both modes
(2026-12-20). Hot-plug reads on GPIO 15 with the display's clocks gated. StarFive's commit order works (`PANEL_CONFIG_EX` 1 → 0); **`DISP_CURRENT_LOCATION` (0x1450) reads 0 while running** — vsync is the evidence. No tree nodes for DC/HDMI: fixed addresses |
| L2 flush | `sifive,ccache0` Flush64 (+0x200): a full 1080p frame (8.3 MB, 129,600 lines) in **~2.0 ms** |
| XFS forks | An inode caches `XFS_FORK_MAX` = 412 bytes of fork (the 1 KiB frame limit); a larger fork is read from the inode's own block (`xfs_inode_fork`), so 1024- and 2048-byte inodes work whole |

---

## 4. Toolchain and build

| Tool | Notes |
|---|---|
| **clang, the host's** (21 on the Fedora 43 workstation, 22 on the Fedora 44 laptop; `--target=riscv64-unknown-elf -mcpu=sifive-u74 -mabi=lp64d`) | builds a freestanding S-mode image with no root. **Since 2027-01-01 with `-flto`: the objects are bitcode and the code is made at the link** (a call that does nothing 2.9 us to 1.6, `docs/kernel/cost-of-services.md`). A function is inlined across files unless it says `noinline`; a frame over the limit is reported at the link; `--copt=-fno-lto --linkopt=-fno-lto` builds the old way, to tell a compiler's doing from the source's. Its headers are admitted by the root `/usr/lib/clang` (`toolchain/paths.bzl`), so a clang upgrade needs no edit |
| `ld.lld`, the host's (19 or newer) | linker, via `--ld-path` = `toolchain/ld_lld.sh`, which runs the first of `/usr/bin/ld.lld`, `ld.lld-23` … `ld.lld-19` the host has. Both machines build the kernel (2026-12-16); the images differ by compiler version, not by source |
| GNU `ar`, `nm` | work on RV64 objects |
| `objcopy`/`objdump`/`strip` | unavailable (x86-only BFD); pointed at a failing command so a new need fails loudly |
| `qemu-system-riscv64` 10.1.5 | `-M virt -bios default` |

**Test tiers (Matt, 2026-12-24).** A check that takes half an hour is not run for a change it cannot see.
- **Quick tier: `bazel test //kernel/...`** — every host test but the deep ones, minutes. Before every commit, with the
  rest of the tree (`//userland/... //tools/...`).
- **Deep tier: `bazel test //kernel:deep`** — the long-running component tests, tagged `deep` and `manual` so no wildcard
  runs them. Today that is `xfs_write_test` (fifteen real `mkfs.xfs` images judged by `xfs_repair`, about 40 minutes)
  and `xfs_powercut_test` (a power cut after every block written, about 23 minutes; they run side by side).
  Run **before a kernel release is pushed** (the definitive push), and by whoever changes the component one of them
  tests (the XFS writer, repair or log: the change is not done without it). A new test that takes more than a few
  minutes joins this tier rather than the quick one.

```bash
bazel test  //kernel/...          # host tests (the quick tier)
bazel test  //kernel:deep         # the deep tier: before a kernel release, or when its component changed
bazel test  //kernel:hil_test     # THE BOARD (manual) — the gate
bazel test  //kernel:qemu_tests   # emulator (manual, sidelined)
bazel test  //kernel:cve          # parser CVE suite
bazel test  //kernel:analysis     # static analysis (manual)
./gen_fuzz_c.sh fuzz_xfs 600        # fuzz one parser; crashers land in //testdata/fuzz/… (replayed by :cve)
./gen_coverage.sh                   # host-test coverage, LCOV + per-directory summary
python3 test/hil/bench.py           # board benchmarks → docs/benchmarks.tsv, fails on a regression
bazel build //kernel:minikern     # the image
python3 test/hil/board.py "console=sbi minikern.halt=poweroff minikern.dontneed" -t 60 -o /tmp/hil.log
```

**The board is the gate.** The QEMU suite is repaired but kept manual and sidelined, for bisecting only.
- **Away from the board:** `test/on_workstation.sh test/prog_qemu_test.sh <image> <program>` runs a self-checking
  program as `/init` in QEMU on the workstation, and `tools/hil/at_home.py <tool>` runs any board tool over the VPN
  (`RIO_HIL_WRAP=tools/hil/at_home.py ./gen_goregress.sh` is the gate).
- **Over Wi-Fi since 2026-12-16: the Purple TestBed Bridge (`docs/WIFI_BRIDGE.md`).** The board's Ethernet
  is bridged onto Wi-Fi (it keeps .20; 100 Mbit, which needs the `dwmac.c` PHY fix of that day), its UART is
  on `192.168.86.29:2323` (raw TCP, both ways, last 8 KB replayed), and GPIO on `:4242`, where **GPIO4
  switches the power rail** (tag `RAIL`, proven 2026-12-16) through a Digital Loggers relay (normally-ON outlet: `SET RAIL HIGH` = off).
  `board.py` does not run over it yet: it still opens a local serial port and GPIO relay.
- **Board wiring on this machine (since 2026-10-28; the ESP32 relay on `/dev/ttyACM0` is gone).**
  One CP210x USB-UART bridge (`10c4:ea60`) does both jobs:
  - Console: `/dev/ttyUSB0`, 115200 8N1, group `dialout`. Only one reader at a time — an open
    `minicom` makes pyserial fail with "readiness to read but returned no data" (`fuser -v /dev/ttyUSB0`).
  - Power: the bridge's GPIO, `/dev/gpiochip1` line 0 (IO0), group `gpio`. **Since 2026-12-15 the power
    brick is on the relay's normally-closed contact**, so energising the relay cuts power:
    `gpioset -c gpiochip1 -d push-pull -t0 0=0` = **off**, `… 0=1` = **on** (measured: ping lost in 1 s,
    U-Boot SPL on restore). The line reads 1 as an input, so a released line leaves the board on. (Between
    2026-12-12 and 12-15 there was no relay and resets were by hand.) `-t0` sets and exits; the line
    keeps its value. Run it as `sg gpio -c "gpioset …"` when the session predates the group membership.
    A CH340 (`1a86:7523`, `/dev/ttyUSB1`) was attached with it; it is not the relay (LCUS bytes and
    DTR/RTS switch nothing).
  - Measured: off → console silent; on → U-Boot SPL to `DRAM: 8 GiB` in 7.8 s, then a boot menu
    (`mmc 1` / `nvme 0` / `Exit`) and the autoboot countdown, which `board.py` interrupts.
  - `board.py` defaults to this; `MINIKERN_RELAY_CHIP` / `_LINE` / `_GROUP` override it.
  - **The board boots from SD by itself** (saved `bootcmd` + `bootmenu_0`, `docs/quick_run.md`); the
    countdown is a boot menu, so the harness leaves it with **ESC** — Enter would boot the SD card.
- Image served over HTTP on `:8780` from `~/vf2`; U-Boot `dhcp`, fetches it, `booti`.
- `test/hil/board.py` = one boot (power-cycle, catch autoboot, fetch, set cmdline, boot, capture).
  `test/hil/suite.py` = the cases; the kernel runs every self-test named on its cmdline in one boot.
- The suite **builds and re-stages the image before every run and digest-checks** it against what the
  web server serves (`bazel cquery` prints a path without building it — that served a stale image).
- Useful cmdline: `minikern.halt=poweroff` (makes a boot a test), `minikern.uart=sbi`,
  `minikern.time=`, `minikern.env=`, `minikern.disk=`, `minikern.diskbench=<MiB>:<blocks>`,
  `minikern.initpath=/abs/path` (the init `minikern.init` runs, default `/sbin/init`, and `/init` when that
  cannot be read, for cards before 2026-12-15: absolute, no `..`, under 128 bytes, else refused with a line and
  `/sbin/init` — a recovery lever, `/sbin/init.prev-<date>` after a bad init deploy; a named path gets no fallback;
  `cmdline_init_path`, host-tested in `cmdline_test`, which also pins that `minikern.initpath` never answers
  for `minikern.init`);
  `minikern.spin=1`; mechanism-off levers `tlbsafe`, `nopreempt`, `nosignals`, `smp=off`, `onetid`,
  `keepadvice`, `noforkleaves`; `nodisklog` keeps klog off the mounted root (every other boot writes
  `/var/log` there — **the board's NVMe drive holds the operator's data**, so a probe of it uses this);
  `xfs_repair=1|check|off` (what a boot mount does with an XFS volume — a damaged group is rebuilt, R5; absent = repair only what is flagged
  `NEEDSREPAIR`; the report also lands in `/boot/xfsrepair.log`); **`/boot/cmdline.txt`** appends `minikern.`
  options to U-Boot's fixed `bootargs` (one line, 512 bytes, firmware keys win; `docs/BOOTING.md`);
  `autotrim`, `trimtest`; `cpuwhy` (per-hart user/kernel/idle, lock, per-pid user time, top syscalls, traps every 10 s); `nothp` turns transparent huge pages off; `lowmap` shares the kernel's low half
  into process tables again (the step C control). `MINIKERN_EXTRA` passes options to `go_qemu_test`.
- **KDL, the kernel debugger** (`kernel/kdl.h`, plan K3): send Ctrl-] Ctrl-] `kdl` to the console's UART. Every hart parks, and
  `help` lists the commands (`threads`, `procs`, `dmesg`, `irqs`, `timers`, `mem`, `r`, `w !`, `cont`, `reboot`). It answers when the
  kernel hangs with its lock held too: a hart that waits for the lock reads the UART itself. A panic lands there.
  `minikern.kdlbreak=<hex>|off`, `minikern.kdltest=panic`; `test/kdl_qemu_test.sh` drives all of it.
  - **From the host: `tools/kdl`** (README there) breaks in over the bridge, runs commands and parses them. Every line a command
    prints is a record, `[name] key=value …`; the tests refuse any other. `tools/hil/hang_dump.sh` takes a dump of a board
    that does not answer, and the Go gate calls it before it cuts the power.
  - **`bt [tid | hart <n>]` names the calls** that led anywhere in the kernel, through traps (`core/unwind.h`). The kernel is
    linked twice: the first link's functions become the second's table (`toolchain/ksyms.sh`), and `.text` comes first, so
    the table moves nothing; an image that does not match its table says so and gives addresses. An inlined function shows
    as its caller. **A hart that hangs with interrupts off never parks, and its registers cannot be read**: for it there is
    only what `KLOCK STUCK` says.
  - **`--define=minikern_hardened=1`** builds a kernel without any of it: no break-in, no table, and a panic names its cause
    and no address (`test/hardened_qemu_test.sh`).
- **Areas** (`core/area.h`, `kernel/areas.h`, `docs/kernel/areas.md`): the memory drivers share with programs and devices.
  `minikern.contig=<MiB>` is the pool for contiguous ones (128; 0 for none), `/proc/meminfo` and KDL's `areas` show them,
  and a driver gives programs its areas by `file_ops.map_area`. `tests/userland/areas` needs `minikern.testdev`.
- **Ports** (X1.3, `kernel/ports.h`, `core/portq.h`, `docs/kernel/ports.md`): message queues that carry descriptors.
  `/dev/port-new` gives a private port; `port <name> owner=… send=…` in the areas policy gives `/dev/port/<name>`, whose
  members are checked as named areas' are (`kernel/membership.h`). `PORT_SEND`/`PORT_RECEIVE` ioctls; 128 messages or
  2 MiB a queue, 64 KiB and 28 handles a message, 32 MiB for all. **Receive rights never travel**: a port's receiving
  descriptor sent as a handle arrives as one that only sends. `/proc/ports`; the board test is `tests/ports/`.
  Wayland on the board goes through them (libwayland's `rio-port.c`, the port `core.servers.display.wayland`).
- **The display's mode, changed while it runs** (2026-12-24): `echo "mode 1920x1080" > /proc/display` (root), with nobody
  holding `/dev/fb0` or the display card (the desktop is stopped first), else EINVAL. `fbdev_set_mode` gives the device
  the new size (its pages were taken for the largest mode at the install, `fbdev_set_room`, so no memory moves);
  `display_jh7110_set_mode` freezes the output, sets the clocks and shows it again. `/proc/display` also lists `modes:` and
  what the monitor `preferred:`. With no `minikern.hdmi`, the mode is the best for the monitor (`display_mode_best`: its
  own, or the largest the transmitter has that fits it; the largest with no monitor read). **At 1080p this board's HDMI
  disturbs the Wi-Fi bridge next to it** (`refs/minikern/2026-12-24-display-mode-switch-and-1080p-network.txt`: the bridge
  itself loses pings, and a better cable lessens it): a test at 1080p must switch back by itself, from a script on the board.
- **The boot screen** (E2.14, `core/bootlogo.h`, `core/bootprogress.h`; redrawn 2026-12-23): a gradient ground, the
  logo printed on it (multiplied: its white is the ground), a thin bar and one status line under it. The bar is the
  boot's real progress from the moment the display is lit: the network, then each program a successful exec loads
  (`uspace_programs_started`), a share of what is left each, and full at the moment a program opens `/dev/fb0`
  (displayd waits a beat, then fades from that picture). The words are pictures of Inter Medium
  (`scripts/make_bootlogo_words.sh` writes `bootlogo_words.c`; the kernel has no font). displayd draws the same
  screen saying "Restarting" or "Shutting down" when `/sbin/reboot` writes `/run/rio-leaving`; a shutdown through
  init does not show it yet. `bazel run //kernel:bootlogo_render -- 1280 720 <frame> out.ppm` shows it on the host.
- **USB keyboards and mice** (E4.5, `kernel/hiddev.h`, `core/usbdesc.h`, `core/hidinput.h`): with `minikern.usb`, every
  root port's device is enumerated, boot keyboards and mice get their interrupt IN endpoints and the boot protocol, and
  the `usbhid` thread polls the event ring every 8 ms (no xHCI interrupt yet). `/dev/hid` (root, 0600, one holder)
  gives 32-byte records displayd reads; `minikern.hidlog` prints them while nobody holds it. Once polling starts,
  `xhci_control` is refused (its wait would eat the endpoints' events). Devices behind a hub on a root port are
  reached (`core/usbhub.h`: route strings, the hub told to the controller, a slow device behind a high-speed hub through
  its transaction translator — the board's case, proven only there). Not yet: hot-plug, hubs behind hubs. QEMU proves
  it end to end, on root ports and (`HID_THROUGH_HUB=1`) behind a usb-hub: `test/on_workstation.sh
  test/hid_qemu_test.sh <image> <hid_test> test/prog_qemu_test.sh` (`refs/minikern/2026-12-22-usb-hid-qemu.txt`). USB stays off by default: hibernation
  was refused while xHCI ran until 2026-12-23 (see Hibernation: USB is restarted after a restore now).
- **IPv4 multicast** (E3.8, 2026-12-24, `core/net/net_group.c`): `IP_ADD_MEMBERSHIP`/`IP_DROP_MEMBERSHIP` (and
  `MCAST_JOIN_GROUP`/`MCAST_LEAVE_GROUP`, Go's x/net), `IP_MULTICAST_TTL` and `IP_MULTICAST_LOOP` on UDP sockets; IGMPv2
  reports on a join, to a query (from the tick, one a group a query window) and a leave. 8 groups an interface, 4 a
  socket. **A socket hears a group only when it joined it itself** (stricter than Linux, where one join opens the port
  to all), a port still has one socket, and a group's packets are taken only as UDP or IGMP: no echo reply, no TCP.
  `tests/userland/multicast` (Linux the reference), `multicast_test` on the host; mDNS from the board is found
  (`refs/minikern/2026-12-24-ipv4-multicast.txt`). Not there: IGMPv3, source filters, IPv6 groups beyond what ND needs.
- **What a dying program left behind** (2026-12-24, for porting large programs: `docs/ui/firefox-port.md`). A process a
  fault's signal ends gets a report on the console: the cause, `pc` and `ra` as offsets into their mappings with the
  mapping's file offset, and any text `a0`..`a2` point at, directly or through one pointer (a program that ends itself
  on purpose has usually just put its reason there). A fault a handler takes prints nothing. `/proc/callerrors`
  (root): `1` prints every refused system call, `2` leaves out the refusals a working program gets all day, `0` off;
  `minikern.errors` is `1` from the boot.
- **A memfd opened again** (2026-12-24): `open("/proc/self/fd/<n>")` of the caller's own memfd is a new description of
  the same memory in the mode asked (`memfd_reopen`). A read-only one refuses writes (EBADF), `ftruncate` (EINVAL), new
  seals (EPERM) and writable shared mappings (EACCES, `mprotect` included: `VMA_NOWRITE`). **A shared file mapping
  grows by `mremap` as the one region it is** (`vma_grow`): grown as a second region it could not be resized again.
  `tests/userland/memfd` checks both, Linux the reference.
- **Descriptors over unix sockets** (2026-12-24, `kernel/unix_rights.h`, for Firefox's IPC): `sendmsg` with SCM_RIGHTS on
  an AF_UNIX stream or datagram socket, `recvmsg` installing them (MSG_CTRUNC when room or the table runs out,
  MSG_CMSG_CLOEXEC). A stream's files arrive with the first byte of the piece they were sent with, and a receive ends
  with that piece, as Linux joins them. `sendmsg` and `recvmsg` use every buffer of their vectors (they used the first).
  A user has at most 1024 files in flight; **sockets held only by files waiting in sockets nothing can reach are
  found and let go** when the limit is met (Linux's collector's rule, under the one lock). A unix socket that is
  O_NONBLOCK, or a send with MSG_DONTWAIT, answers EAGAIN instead of waiting for room. Not there: SCM_CREDENTIALS,
  SO_PEERCRED, MSG_PEEK on unix sockets, SOCK_SEQPACKET. `tests/userland/unixfd`, Linux the reference.
  **A process may hold 1024 descriptors** (`FD_MAX`; it was 256), and the machine 2048 open disk files (`FILES_MAX`).
  **`poll` on a TCP socket says POLLHUP only when both ways are shut**, and POLLRDHUP with POLLIN for the peer's FIN
  (it said HUP at the FIN, and Firefox dropped every connection its server finished first).
- **A file's page is filled before it is mapped** (2026-12-24, `back_file_page`). It was mapped zeroed and filled
  after, with a possible wait for the disk in between: another thread of the process that came to the page meanwhile
  ran or read zeroes (SIGILL where memory, looked at afterwards, holds a sound instruction; silent for data). The harts'
  instruction caches are told before the mapping too. Found with Firefox, whose dozens of threads fault one library in.
- **Every operation of the filesystem is a transaction** (2026-12-25, plans K6.2 to K6.5; `core/xfs/xfs_txn.c`,
  `refs/minikern/2026-12-25-transactions.txt`). The log carried inode cores only; directories, allocation trees and
  group headers were written in place, so a power cut between two blocks of one operation left neither the
  filesystem before it nor the one after.
  - **How a block gets into the log.** The block cache tells the filesystem of every block marked dirty
    (`bcache_set_dirty_hook`). Inside an operation (`xfs_txn_begin` .. `xfs_txn_end`, which wrap the fourteen calls
    that change a filesystem: create, mkdir, link, symlink, unlink, rmdir, rename, truncate, file write, chmod, chown,
    utimes, attr set and remove) the block is joined: pinned, so it cannot be written back, and logged whole with
    the rest under one commit when the outermost operation ends (`xfs_log_transaction`: buffer items in Linux's
    format, over as many records as it takes, an id of its own). **A new call that changes the filesystem must be
    wrapped the same way**; `xfs_txn_counts` says how many blocks were changed outside any operation.
  - **A file's contents are never logged**: `bcache_dirty_untold`, `bcache_get_zeroed_untold` (the write of a chunk,
    a zeroed or copied block, a truncate's tail). A logged image of a block that became a file's would be put back
    over the file at a replay. For the same reason **a freed block is cancelled** (`xfs_txn_freed`, a cancel item)
    when the open log has an image of it.
  - **Not one transaction:** an operation that changes more than 256 blocks (or half the cache) is logged in parts;
    one larger than the whole log (a test's of four blocks) is written in place at once. Mount, replay and repair
    are outside transactions and write their own blocks, as before.
  - **Operations wait for the log together** (2027-01-02, `xfs_txn.c`'s top). An operation that ends leaves
    its blocks joined and unsealed; the set is logged as one transaction, each block once (`xfs_txn_flush`):
    at a log force, before a checkpoint, before anything else is logged, when the set is a sixteenth of the
    log or half of what may be held. **A block an operation freed is kept from the allocator until then**
    (`xfs_txn_busy`, up to 32 runs; more, or a freed block the log has an image of, and the operation is
    logged at its end): a freed block could otherwise be a file's at once, and contents go to the device
    with only the log's blocks ahead of them. An allocator that finds no room but among the blocks kept
    back has the log made mid-operation (`xfs_txn_log_in_parts`, counted with the transactions in parts).
    **Whatever writes a volume's blocks in place, forces its log or logs by itself calls `xfs_txn_flush`
    first; whatever frees blocks does so through `xfs_txn_freed`.** A power cut loses the operations that
    waited, all or none. `minikern.logeach` is the control; `operations_that_waited_for_the_log` in
    `/proc/kcost`. The deep tier's power-cut test now has fewer cut points in its "no checkpoint" pattern
    (48, was 233): there are fewer writes to cut between.
  - **A block in the cache may owe checksums** (2027-01-02): a whole block's since 2026-12-25, and since
    now an inode's or a header sector's in a block the waiting operations hold (`bcache_owe`, up to eight
    equal parts; `seal_what_is_owed` pays when the log is made). **Whoever sums a cached block itself, or
    keeps its bytes to put back, has the log made first** (`xfs_txn_flush`, `xfs_flush`): `xfs_repair` and
    `xfs_check` do; `xfs_crc_ok` asks `bcache_is_owed`.
  - **A record that did not reach the device whole ends the log** (`xfs_log.c`, `end_at_the_last_whole_record`): a
    dirty log is walked from its tail, each record's data blocks must carry its cycle and its checksum must be
    right (and its cycle and place must be the ones the tail's lap puts there: a guard, no failing case is
    known), the head goes back to the first that fails, and what lay past it is stamped as not yet written.
    The checksum covers the header as a 64-bit Linux pads it (328 bytes, `XLOG_REC_STRUCT_PADDED`); this kernel
    wrote 324 until now, and reads either.
  - **Each transaction has an id of its own**, and the replay keeps the committed ones in a set of up to 12,288
    (it was a list of 512, and one id for all: a transaction cut before its commit was applied because an earlier
    one had committed). The writer checkpoints before the log holds 4,096 open.
  - **Operations by path return after their commit is in the cache** (`settle_later`, K6.5), not on the device:
    the `filepages` thread checkpoints within 2 s, `fsync` and `sync` at once. A power cut loses up to 2 s of
    them, each whole or not at all (on the board: forty files made 3 s before the relay cut the power were all
    there, a directory made in the last instant was not, and the root mounted read-write each time).
    `minikern.writethrough` checkpoints before each returns, as before. A boot that ends by `minikern.halt`
    flushes first now (it left its last writes unwritten).
  - **The tests.** `//kernel:xfs_powercut_test` (deep tier): a sequence of 35 operations with the power cut after
    every block the device takes, on four kinds of image and three checkpoint patterns; the mount must leave the
    tree as after a whole number of the operations and `xfs_repair -n` nothing to say. `xfs_writecheck`'s
    `txnbatch` and `txncut`. A seventh pattern runs the sequence 120 times so that the log wraps.
    `test/powercut_qemu_test.sh` (by hand, `on_workstation.sh`): the whole kernel under QEMU, killed at random
    moments under `tests/userland/churn`, then booted and judged by `xfs_repair -n`; `POWERCUT_KEEP=<dir>` keeps a
    failing disk. Most cuts land on a clean log (the hand-over checkpoints at once): it tests the kernel around
    the log more than the replay, which the host test covers. The buffer items carry no buffer type in their flags, which Linux's recovery
    wants on v5: **a log this kernel leaves dirty has not been replayed by Linux** (xfs_logprint reads it).
- **What a path names is remembered, and the block cache is large** (2026-12-24, plan K5.5;
  `refs/minikern/2026-12-24-names-and-blocks.txt`). A `stat` cost 0.4 ms for `/bin/sh` and 1.1 ms for five
  components, with nothing read from the disk: the path was walked from the root once for every prefix (is it a
  link?) and three times more whole (mode, owner, times), 22 entries of the volume and 72 inode reads for one call.
  - **Names kept** (`xfsmount.c`, "names kept in memory"): what the directory search answered for a prefix (an inode
    number, or no such name) and, once its inode was read, its kind (directory, link, other). A walk
    (`look_up_kept`) reads one inode, at the end. **Entries are made only under a shared hold of the volume, and
    every exclusive hold forgets them all** (`enter_volume_for`; not the page cache's writes and checkpoints, which
    change no name): nothing changes a name without one. "Is this prefix a link?" is answered from the names alone,
    with no lock (`kept_kind`): an entry that stands means nobody has held the volume exclusive since. A live repair
    pauses them. **A new way to change names must go through `enter_volume` exclusive or call
    `xfsmount_forget_names`.** `stat` takes everything in one entry (`xfsmount_stat_whole`).
    `/bin/sh` 72 us, five components 94 us. `minikern.nonames` is the control; `tests/userland/names`, Linux the
    reference; counts in `/proc/blockcache`.
  - **The root's block cache holds 8,192 blocks** (32 MiB; it was 64): `bcache_init_large` gives it an index by
    block number and picks a victim as the least recently used of a 64-slot window. `minikern.blockcache=<blocks>`
    (64 is the old cache). `bcache_test` runs it against a model; `/proc/blockcache`.
- **Files are read and written in memory, and reach the disk behind** (2026-12-24, plans K5.3 and K6.1;
  `core/pagecache.h` the cache, `kernel/filepages.h` the kernel's half). A descriptor of a regular file on this
  kernel's XFS reads from and writes into the file's pages, one set per volume and inode: a `write` returns once
  the bytes are in memory, and every reader (another descriptor, `stat`, a shared mapping) sees them at once. Before
  this a `read` looked the path up each time and went to a 64-block cache, and a `write` did that and then
  checkpointed the whole filesystem to the device before it returned (65 us and 366 us a call under Firefox).
  - **When the disk has it.** The `filepages` kernel thread hands every file's dirty pages to the filesystem each 2 s
    and checkpoints at once. `fsync`, `fdatasync`, `msync`, `sync` and `syncfs` (both new: the kernel had no `sync`) do
    it at once, `xfsmount_flush` (shutdown, restart, hibernation) flushes the cache first, and so does anything that
    reads a file past the cache (`execve`, a private mapping, the kernel's readers by path: `tell_the_cache_of_a_read`).
    A power cut loses up to about 2 s of writes.
  - **The flusher's hand-over is checkpointed at once** (`to_the_device`): a file's new length is in the log (every
    operation is a transaction now, see above) but its contents are in no log, and the checkpoint puts both on the
    device together. **An `fsync` forces the log and does not checkpoint** (2026-12-25, K6.5; `to_the_log`,
    `xfsmount_force_log`, `xfs_force_log`): the log to the device, then files' contents (`bcache_write_where` with
    `xfs_txn_is_contents`: every dirty block the open log has no image of), then a device flush; the blocks the log
    describes wait for the flusher's checkpoint, and the log stays open. 6.3 ms to 5.2 ms an `fsync` under Firefox's
    first start. **Contents ahead of the log was tried and withdrawn, twice**: it lets new data land in blocks a file
    removed a moment ago still owns on the disk. `xfs_writecheck`'s step `fsynccut` cuts the power straight after a
    force and asks for lengths and contents.
  - **What is told to whom.** `xfsmount` asks the cache for a file's length (`stat` must say what was written) and
    tells it before the kernel writes or cuts a file by path (`pagecache_invalidate`: dirty pages written, all pages
    dropped, the length asked again) and before a name goes (`pagecache_discard` for the last name: nothing is
    written). **A new way to change a file's contents below the cache must tell it** (`tell_the_cache`), before the
    volume is entered: the cache answers by writing, which enters the volume itself.
  - **Shared mappings map the same pages** (`filepages_map`; this replaced `kernel/sharedfile.h` of the same day):
    a store through a mapping is read by `read` at once. Nothing says which pages a mapping stored into, so `msync`,
    `fsync`, the last unmap and `sync` write every page of such a file, and the flusher none of them. No SIGBUS past
    the end of a file; a file cut while mapped keeps its old pages in the mappings.
  - Clean pages are given up when memory is wanted (`shrink_the_caches`); past 64 MiB of dirty pages a writer writes
    its own file out before it goes on. `/proc/filepages`; `Cached`, `Dirty`, `MemAvailable` count them.
    `minikern.writethrough` is the control (every write handed over and checkpointed before it returns).
    `pagecache_test` (a random run against a model), `tests/userland/writebehind` and `sharedmap`, Linux the reference.
- **A readiness change wakes who watches the file** (2026-12-24, plan K8.1, `kernel/pollwait.h`). Every waiter in
  `poll`, `select` and `epoll_pwait` slept on one key and every change anywhere woke them all, each to look at all it
  watches under the lock and sleep again. A waiter sleeps on a record of its own now; the look before the sleep puts
  each file it meets (`pollwait_met`, in `ready_of` and the epoll scans, nested instances included) into a 256-bit
  filter, and `file_readiness_changed(f)` wakes the waiters whose filter has f's bit. The filter errs one way: a waiter
  may wake for nothing, never miss a file it looked at. `file_readiness_changed(NULL)` wakes all (the console, fences).
  **A new pollable object must call `file_readiness_changed` with its file** when its answer changes; the 50 ms slice is
  still the net, and the old key is still woken for blocking reads. Loading onet.pl in Firefox: 512,000 thread
  switches in 20 s became 100,000, 0.9 pollers woken a change instead of all. `/proc/klock`: `readiness_changes`,
  `pollers_woken`, `pollers_woken_unfiltered`. `minikern.wakeallpollers` is the control. `tests/userland/pollwait`.
- **The system's state as shared memory, `/dev/system_info`** (2026-12-24, plan K8.4; `core/sysinfo.h` the layout,
  `kernel/sysarea.h`). Processors, memory, load, temperature, mounts and every process in eight pages anyone may map
  read-only: a monitor's sample is a copy of memory, no `/proc` file opened. The kernel takes a picture once a second
  **only while somebody has it open or mapped**; `changes` is odd while it writes (read, copy, read again). statsd uses
  it (`internal/adapters/sysarea`) and fell from 230 ms of CPU in 20 s to 3. `fill_us` in the header is what a picture
  cost. A new field is a new `version`; the Go decoder's tests pin the offsets.
- **What a thread switch costs, and the instrument that found it** (2026-12-24,
  `refs/minikern/2026-12-24-switch-cost-and-shared-files.txt`). `/proc/klockphases` (counted with the sites; `echo 1 >
  /proc/klocksites` starts both on any boot) gives the time inside lock holds by the tag the holder was in. Under
  Firefox every hold cost 60 to 170 us whatever the call; four causes, each measured:
  - **`rdtime` is a trap into the firmware (418 ns).** A hart spinning for the lock read the timer every turn: 3 million
    traps a second. The wait times itself with `rdcycle`. `timer_ns_recent()` is the hart's last reading, for whoever
    decides in milliseconds; `counter_reads` in `/proc/klock` counts the real ones. Never use it for a time a program is told.
  - **The comparator is set only for sooner** (`timer_arm_at`): armed for later, the old setting fires early once and
    the next arm is exact. 42,000 SBI calls a second became 3,400. `minikern.eagertimer` is the control.
  - **Runnable threads are counted as states change** (`set_state`, the only place a thread's state is written):
    `runnable_count` and `total_weight` walked 512 entries at every switch. The tick checks the counts against a walk one
    tick in 64 (`count_drifts` in `/proc/klock`: 0 unless a state was written past `set_state`).
  - **`timer_housekeeping_due` keeps its answer a millisecond a hart**, ended at once by a beat that ran or a hook added
    (it asked every hook, the network's walking its connections), and nanoseconds to counts is one multiply here.
- **The soonest deadline comes from a heap** (2026-12-24, plan K8.2, `core/deadlines.h`). The scheduler walked the
  sleepers for it at every return to a program: 1.18 us a time, a million times in 20 s under Firefox. Each sleeper
  is in the heap once (`note_deadline`), the top is the answer, and **an entry may be stale** (nobody takes a thread
  out when it is woken early: the wake paths are many): each answer is checked against the thread (`still_sleeps_until`)
  and a stale one dropped then. The tick wakes what the heap says is due; the walk for late wakes runs one tick in 64
  as the net under it. A timer wheel was built and measured beside it (0.14 us against the heap's 0.07) and not kept:
  `refs/minikern/2026-12-24-deadlines.txt`. `minikern.deadlines=scan` is the control. Firefox idle: 63% idle to 74%.
- **The vDSO** (2026-12-24, plan K7.2; `arch/riscv/vdso.S`, `kernel/vdso.h`). Every program has two pages under its
  signal trampoline: the kernel's page of the clock (`struct vvar`: the epoch as `wallclock_show_in` keeps it, the
  counter's rate) and a shared object whose `__vdso_clock_gettime` (version `LINUX_4.15`) reads the plain clocks in
  user mode; AT_SYSINFO_EHDR names it, and musl and Go use it unchanged (531 ns a call against 2,261 through the
  kernel; `rdtime` itself is 418 ns, emulated by the firmware). **The image is written out by hand as data** (ELF
  header, program headers, dynamic section, SysV hash, symbols, version tables, then the code): the toolchain cannot
  post-process a linked object. Its hashes are the ones Go's runtime compares (`0xae77f75`, `0xd35ec75`); the offsets
  of `struct vvar` are in the assembly too, pinned by `_Static_assert`. Both frames are the machine's, shared into each
  program (`mem_share_page`), never paged out; a program that makes them writable gets its own copy.
  **The coarse clocks** (K7.3) are a word of that page, `coarse_ns`: told the time at every return to a program
  (`trap_set_time_sink`) and by the 10 ms beat, only forward (`vdso_note_time`), read with no `rdtime`: 61 ns a call.
  `minikern.novdso` is the control. `tests/userland/vdso`, Linux the reference.
- **Calls answered without the kernel lock** (2026-12-24, plan K7.1, `kernel/fastcall.h`). The trap handler asks
  `fastcall_try` before it takes the lock: `clock_gettime` of the plain clocks, `getpid`, `gettid`, and the four uid and
  gid calls are answered there; anything with more to it (a seccomp filter, a thread told to end, a signal to take,
  tracing, a CPU-time clock, an unaligned or absent address) goes the usual way untouched. **The answer is stored by
  two instructions the trap handler knows** (`trap_store_pair_raw`): without the lock another thread can unmap the
  address at any moment, so a fault there is turned into "did not store" and the call retried the usual way, never
  taken as a kernel fault. The wall clock's three words are read as one (`wallclock_ns`, a change counter). **Whatever
  joins this list may read only what is the thread's own, or one word, or guarded like the clock.** `/proc/syscalls`
  does not count these calls; `/proc/klock` does (`calls_without_the_lock`, `guarded_store_faults`).
  `minikern.nofastcalls` is the control. `tests/userland/fastcalls`, Linux the reference.
- **A futex wake that would wake nobody takes no lock** (2026-12-25, plan K8.3). Seven wakes in ten under a browser
  find no waiter, and each searched every thread under the lock. `futex_interest[]` in `sched.c` counts, by (address
  space, address), the threads between `sched_futex_expect_user` (called **before** the wait reads the futex word) and
  `sched_futex_expect_no_more`; `fastcall_try` answers a private `FUTEX_WAKE` with 0 when the bucket reads 0. **The
  order is the whole argument**: the waker changed the word before it called, so whoever is not yet counted will read
  the changed word; both sides fence between their store and their load. A requeue moves the count with the waiter.
  **A process's own seccomp filters are run on the short way** (`its_filters_allow`), on the same arguments as the long
  way and only a plain allow passes: without that every sandboxed process (all of Firefox's children) took the long
  way for everything. A filter is published whole (`seccomp_add_filter` stores the count last, atomically).
  `/proc/futexes` counts waits, wakes and how they ended. **A wait whose word has changed already takes no lock
  either**: the word is read under the trap handler's guard (`trap_load_user_word`, the load between the guarded
  store's two labels) and a private, untimed `FUTEX_WAIT` on a word that no longer matches is answered EAGAIN
  there. A wait that will sleep, a timed one and a wake that finds somebody take the lock as before.
- **The filesystem's cache** (2026-12-24, plan K5.1; `core/filecache.h` the bookkeeping, `kernel/filecache.h` the rest).
  A file mapped (`mmap` of a disk file) or run (`execve`: program, interpreter, loader) is read once, shared by every
  process and **kept after its last user until a program wants the memory** (`mem_set_shrinker`: asked before a user
  allocation is refused; it also keeps 128 MiB free for the kernel's own). Keyed by volume and inode, never a path.
  Nothing older than the file is served: an entry is dropped when the file is opened for writing, when a writer closes,
  at truncate, unlink and a rename over it (`xfsmount_set_change_hook`), and when its size is not the file's; a file
  with a writer open is not cached. Only this kernel's XFS, not netfs or FAT. **A change made by the kernel itself
  through `xfsmount_write` that keeps the size is not seen**: no program maps such a file today. `/proc/filecache`,
  `/proc/meminfo` (`Cached`, `Dirty`, `MemAvailable` = free + idle cache), `sysinfo`'s `bufferram`;
  `minikern.nofilecache` is the control. `tests/userland/filecache` (Linux the reference), `filecache_test`.
  **Mappings share its pages** (K5.2): the cache keeps a file in page frames of its own, and a private file mapping
  maps those frames (`map_cache_frame`), read-only, `PTE_COW` where the region may be written, so the first store
  copies; a frame goes when its last user does, the cache or a program (`mem_free_pages` counts). Such a file gets no
  2 MiB pages (each would be a copy). 105,897 pages of Firefox's were not copied, and its start went from 103 s to
  67 s. **A frame held by more than 254 address spaces is never freed** (the count saturates, `pmm_free`).
  `minikern.nosharepages` is the control. Not yet: `execve`'s own segments (the loader still copies them), `read()` (K5.3).
- **`epoll_pwait` and `poll` wait in the kernel** (2026-12-24, `wait_ready`): until what they watch is ready, the
  time is up, or a signal comes (EINTR). `epoll_pwait` used to return 0 at the first wake of the poller key (any
  readiness change anywhere) and after 10 ms of a wait "for ever"; `poll` looked again each 1 ms. With Firefox's ~30
  polling threads that was 9,400 empty returns a second and the kernel lock held 80% of the time (load 17, 1% idle).
  The slice is 50 ms and only a net: **an object that becomes ready must wake `SCHED_POLLER_KEY`** (the console did
  not). `tests/userland/pollwait`, Linux the reference.
- **memfd seals and `fallocate`** (2026-12-22, for Wayland clients): `MFD_ALLOW_SEALING`, `MFD_NOEXEC_SEAL`,
  F_ADD_SEALS/F_GET_SEALS with SEAL, SHRINK, GROW, EXEC kept as Linux keeps them; **F_SEAL_WRITE and
  F_SEAL_FUTURE_WRITE are EINVAL** until writable shared mappings are counted. `fallocate` mode 0 grows an object
  with a size of its own (seals honoured); other modes and disk files are EOPNOTSUPP. `tests/userland/memfd` checks
  both, Linux the reference.
- **mremap of shared file mappings and read-only shared views** (2026-12-22, for GTK): `mremap` grows or moves a
  `MAP_SHARED` mapping of a memfd, an area or a device (the new part is more of the same file, bounded by what the
  file answers for); private file mappings are still refused. `MAP_SHARED` of a disk file opened read-only with no
  `PROT_WRITE` is served as a private view marked `VMA_NOWRITE` (`mprotect(PROT_WRITE)` is EACCES, as Linux); a
  writable shared mapping of a disk file maps the page cache's pages since 2026-12-24 (`kernel/filepages.h`).
- **The GPU's nodes** (`minikern.pvr`, off until a driver stands behind them): `kernel/drmdev.h`, `drm_syncobj.h`,
  `pvr_bo.h` (buffers: uncached areas). `echo 1 >
  /dev/rio-drmtrace` records every request in the form of the oracle's strace, and `tools/linux/ioctl_diff.py <a> <b>` compares the two.
  A new request is right when `tests/userland/dri` passes on the Linux oracle **and** the diff is empty.
- **The GPU's driver** (`drivers/pvr/`, plan C): what Linux's files of the same names do, over `third_party/c/powervr` (its
  headers, unchanged, under MIT: never edit them, import again). `echo 1 > /dev/rio-gpu` switches it on and `echo 0` off,
  **not the boot**: what hangs the bus must not keep the board from starting. `cat /dev/rio-gpu` is every register access in
  the oracle's form, and `tools/linux/reg_diff.py refs/linux-oracle/regs/probe.log <it>` compares. Other words:
  `sleep`, `wake`, `reset`, `ping`, `log 80007ffe` (then `cat /dev/rio-gpu-log`: the firmware's own log), and `hang` and
  `assert` to break it. KDL: `pvr_info`, `pvr_regs`, `pvr_fwtrace`, `pvr_kccb`, `pvr_fwccb`. A crash is found within a
  second or two and the firmware started anew; with `minikern.pvrkdl` the machine stops in KDL first.
  The firmware is read from `/lib/firmware/powervr/`, and is never in this repository. `DEV_QUERY` (`kernel/pvr_query.h`) is
  right when `tests/userland/pvrquery` prints what `refs/linux-oracle/dev-query.txt` has, and the address spaces
  (`kernel/pvr_vmctx.h`) when `pvrvm` prints `refs/linux-oracle/vm.txt`; `pvrvm stress 1500` must leave `Areas` as it was.
  What the firmware is told: `sleep`, `rewind`, `cat /dev/rio-gpu-memory`, and `tools/linux/fw_diff.py` against the oracle's.
  Opening a DRM node switches the GPU on. KDL: `pvr_mmu [address]`, `pvr_bo`, `pvr_ctx`.
  **Jobs** (`kernel/pvr_sched.h`): all of it runs without sleeping (`pvr_sched_run`) but for giving back what jobs held, which the
  thread `pvr_sched` does; nobody else may wait for the firmware in the interrupt's thread, whose wake they wait for. The test of it
  is the ladder (`/usr/lib/rio/gpu/run_ladder.sh`, with `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1`): checksums as in `refs/linux-oracle/ladder`,
  and `ioctl_diff.py` against its strace. T7 takes 40 s, as it reckons its picture on the CPU too. Without work the GPU sleeps after 2 s.
  What misbehaves is tested with `tests/gpu/misbehave forever|wild` (`refs/linux-oracle/misbehave.txt`): the firmware ends an endless job after
  30 s; a killed program's spaces are unmapped so that its jobs end at once. **The age of a job says nothing**: it may wait behind others.
  Only when no job ends for 60 s is the GPU reset, and that loses everybody's jobs, whose programs are told VK_SUCCESS, as on Linux.
- **The video unit** (`drivers/vpu_jh7110.h`, `kernel/vpudev.h`; Matt 2026-12-26): the JH7110's Chips&Media WAVE511
  decoder (H.264, H.265), a driver of our own written from reading StarFive's tree (`vpu_dec@130A0000`: PMU domain
  bit 3, syscrg clocks 76 and 70 to 73, resets 47 to 50 and 53, interrupt 13; the mainline tree the board boots
  with has no node, so the addresses are fixed) and Linux's `wave5` (GPL-2.0 OR BSD-3-Clause: **read, never
  copied**). `echo on > /proc/vpu` powers it (it answers "WAVE", code 0x5110); `echo boot` also reads
  `/lib/firmware/wave511/wave511_dec_fw.bin` (Chips&Media's, fetched from StarFive's buildroot, never in this
  repository) into 3 MiB of one run past the caches and below 4 GiB (the unit's address registers are 32 bits
  and it does not look in the caches), starts it and asks who it is: revision 230786, started in 1 ms. **Not
  switched on by the boot.** `cat /proc/vpu`.
  - **It decodes** (`kernel/vpu_cmd.h` the commands, `vpu_session.h` an instance and its stream, `vpu_pictures.h`
    the frames and the loop, `core/vpubuf.h` the sizes, host-tested). `echo "probe <file>" > /proc/vpu` reads a raw
    H.264 stream's header (Annex B); `echo "decode <file>"` decodes it to its end and says how fast, with checksums
    of four shown frames. Big Buck Bunny at 1080p: 3,600 pictures of the 30 fps film and 7,200 of the 60 fps one,
    no errors, **97 pictures a second** (about 5 ms a picture inside the unit; FFmpeg on all four processors: 23),
    and the four frames are bit for bit a software decoder's (`refs/minikern/2026-12-26-video-unit-decodes.txt`).
  - A command is: its arguments into the registers from 0x100, the command word, a request for the unit's
    attention, wait until "not busy", read whether it was taken. **The same offset means different things to
    different commands**: each file names its own. The header and each picture are queued commands: they end with a
    reason raised (`vpu_wait_reason`), which is polled every half millisecond for now (no interrupt handler yet),
    and their result is asked for with a query.
  - The stream goes into a 4 MiB ring past the caches; the unit's read pointer is asked after each picture and the
    ring topped up. Frames: the decoder keeps its own packed ones (with offset tables and motion vectors), and
    writes each picture to be shown unpacked as NV12 into a second set, which is given back by a query once used.
    All of it is one-run memory from the contiguous pool: 50 MiB for 1080p with six frames of each kind.
  - **It plays** (`echo "play <file>" > /proc/vpu`): each shown frame goes to the display controller's scaling
    plane as it is, NV12 (`dc8200_overlay_show` with `chroma`, `dc8200_overlay_next` for the addresses of each
    later one; the plane converts with a BT.709 table derived in `display_yuv709_table` and scales to the
    screen), at the stream's rate, through a port the composition root gives (`vpu_pictures_set_screen`). Nothing
    is copied and no pixel passes a processor. Both films, two minutes each: every frame on time (3,600 in
    119.995 s; 7,200 in 120.012 s), none late, none under six busy loops either, the machine 96% idle at 1080p60.
    **A played frame is held for two pictures** before the decoder gets it back (the controller may still scan
    it), so the unit is given two more shown frames than the stream needs: with only what it needs it ran out
    after 15 frames and a picture command never ended.
    **Nobody has looked at the monitor yet**: the plane is not in the framebuffer, so no screenshot shows it.
  - **For programs: `/dev/video-decoder`** (`kernel/vpu_node.h`; root and `video`, one holder): `write` a raw
    H.264 stream, `VPU_IOC_NEXT` for the next frame to show, `VPU_IOC_SHOW` to put it on the plane now (the player
    decides when, by its sound), `VPU_IOC_DROP` for one that came too late, `VPU_IOC_END`. Not V4L2. `rio-video
    -hw` plays through it: 1080p60 with sound, 2,676 of 2,677 frames shown in 45 s, none dropped.
    Three things it taught: **a picture command the unit has not finished is not asked again** (it says "more
    stream first" and keeps the command; asked again the queue of two fills and results come out of step);
    **a device that answers "again" to a blocking `write` must say when it is ready** (`chardev_wake`): the kernel
    sleeps the writer until then, and a reader slept on while its film stood; and the header is tried after
    16 KiB, since a film that opens on black sends less than 256 KiB in two seconds.
  - **A write to the device is whole pictures, taken whole or not at all** (2026-12-27). The unit is told the
    stream ends where it was written to and decodes what it has: a picture that arrived in two writes, with the
    unit run dry between them, came out broken, and every picture built on it (a test that wrote 64 KiB at a
    time: frame 250 was 23 levels a channel from a software decoder's). EAGAIN when there is no room for all of
    a call, EFBIG for one larger than the 4 MiB buffer.
  - **A frame as a GPU buffer: `VPU_IOC_FRAME_GPU`** (2026-12-27, for VLC in a window). The frame's whole pages
    as a dma-buf (a part of the frames' area, as `NAMEDAREA_IOC_GPU_PART` gives a window's), with where the
    frame begins in it and where its chroma begins; GL samples luma and chroma as two textures and converts in
    a shader, and the program gives the frame back with DROP once the GPU has read it. `tests/gpu/gl/vpuframe`
    proves it against a software decoder (2.6 levels a channel) and times it (41.7 frames a second into
    960x540). ENOTTY without `minikern.pvr`.
  - **A frame for a processor: `VPU_IOC_FRAME_AT` and `mmap` of the device** (2026-12-27, for Firefox's
    decoder process, which cannot draw with the GPU itself). The mapping (shared, read-only) is the shown
    frames' memory, and the call says where a frame lies in it; the program copies it out and gives it back.
    **The shown frames are ordinary cached memory since then**: past the caches a 1080p frame took 34 ms to
    copy (every load a trip to DRAM), now 7 ms. The unit does not look in the caches, so the zeroes the memory
    is given with are written out before the unit starts (`shown_memory`), and a frame's range is dropped from
    the caches before a processor reads it (`vpu_pictures_frame_for_cpu`: the call does it, and so does the
    kernel's own checksum). No processor writes a frame. `tests/userland/vpucopy`: frame 300 the same bytes
    either way, the four reference sums unchanged, 62 frames a second decoded and copied at 1080p; VLC's GPU
    frames as before.
  - **Eighteen shown frames, not eight** (2026-12-27): the stream's six and twelve to spare (`FRAMES_SPARE`), told
    to the unit in "set frames" commands of eight (`register_shown_frames`: each batch names its frames'
    numbers and whether it is the first and the last; three batches at 1080p). A browser that takes frames
    as GPU buffers holds nine or ten all the time (its queue, and those its compositor lets go of only as
    newer ones come); with eight to spare, and a limit of seven out, its film stopped. 56 MiB of the
    contiguous pool at 1080p instead of 25, which leaves 28 MiB of the 128 free while a 1080p stream is open.
    Frame 300 (in the second batch) is the same bytes; the four sums are unchanged; `vpucopy` copies 300
    further frames at 55 a second.
  - **A stream begun anew uses the memory it had, and a stream of another size lets all of it go first**
    (2026-12-27, `unit_memory_of`, `let_go_the_misfits`). Each of the five areas was freed and made again
    in place of its like. A program's GPU buffers of old frames keep the old shown area alive, so a 1080p
    stream begun anew (a seek, a browser's skip to a key frame) wanted two sets and was refused; and a
    1080p stream after a 720p one found no single run for its shown frames between the smaller stream's
    other areas, with 91 MiB free ("vpu: no 55080 KiB in one run"). Same size: the areas are used again
    (what only the unit reads zeroed, the shown frames left, since a program may still show one).
    Another size: all let go, then the largest asked for first. 480p, 240p, 720p, 1080p, 1080p, 720p,
    1080p in a row through `vpuframe`: every one decodes, the same stream gives the same checksum.
  - **What the unit wants of whoever feeds it** (2026-12-27, found with VLC's module):
    it keeps about five of its frames for showing busy itself, and with every other one out with the
    program it decodes nothing; its commands then pile up and it refuses them ("reason 0x1", in the log), for
    good. A program keeps at most thirteen of the eighteen out (it was three of eight). Asked for a frame when it has nothing left to decode, it
    answers only after its own "stream empty" some 40 ms later, which must be waited out (leaving sooner broke
    the sequence): a program asks once for each picture it wrote. The device tells the unit of new stream only
    when a picture command is waiting for it; the next command names the stream's end anyway.
  - **Stopping "every counter" stops the cycle counter** (2026-12-28). The firmware-counter code of the day
    before (`arch/riscv/sbifw.c`, for `/proc/misaligned`) let go of whatever counters a hart had by naming
    all of them to the firmware's "stop": the first is the hardware's cycle counter, and `rdcycle` stood
    still on every hart from then on. The kernel lock times its holds by it, lets others in after half a
    millisecond of one hold by it (`klock_let_others_in_when_long`) and finds a stuck hart by it: all three
    were dead for a day, and it showed only as `/proc/klocksites`, `/proc/klockphases` and `/proc/klock`
    giving counts and no times. Only the counters the firmware describes as its own are named now
    (`firmware_counters`). **Every measurement of 2026-12-27 after the misaligned counters went in was
    taken on that kernel.** A check for next time: `worst_hold_us` in `/proc/klock` is not single digits.
  - **The GPU's firmware switches contexts** (2026-12-28, found by probing it as a black box, which Matt
    allowed that day; its licence forbids taking it apart). The driver sets the OS configuration flags
    `CTXSWITCH_TDM|GEOM|FRAG` (`pvr_fw.c`), which Linux leaves 0: without them a high priority changed
    nothing, the firmware finishing what it had begun. `minikern.pvroscfg=<hex>` gives the word
    (0: Linux's way) and `minikern.pvrcfg=<hex>` is OR-ed into the system's flags, both from
    `pvr_rogue_fwif.h`: the way to try a flag and measure. `fw_diff.py` against the oracle now differs in
    that one word.
  - **`vsync_last_us` in `/proc/display`** (2026-12-28): when the last vsync was, on the clock programs read
    as CLOCK_MONOTONIC. With `refresh_mhz` a program knows where the beam is; displayd copies a finished
    rectangle into the scanned frame only when the beam is not in it (`userland/ui/displayd/src/beam.h`).
  - **`node_frames_given` in `/proc/vpu`** (2026-12-28): the frames handed to programs since the boot. Read
    once a second it is a film's rate that asks nothing of the player, whose own log is a write to a file.
  - **A reboot hung once with the unit in that refusing state** (2026-12-27: the console's last line was
    "reboot: restarting", the relay brought the board back). Not reproduced, not understood.
  - Not there yet: the unit's interrupt, H.265, a stream that changes size, two commands
    in flight (the queue takes two), a place on the screen other than the whole of it, seeking.
  - **`minikern.contig=` in `/boot/cmdline.txt` does nothing**: the pool is taken (`areas_start`) before that file
    is read. It works from the firmware's bootargs. The default is 128 MiB since 2026-12-26 (Matt), it was 64.
- **The scheduler has a lock of its own, inside the kernel lock** (2026-12-28, plan K4.2 stage 2a,
  `docs/kernel/locking.md`). Every function of `sched.c` that changes a thread's state begins with `SCHED_ENTRY`:
  the outermost one on a hart takes the spinlock (interrupts off, owner recorded) and gives it at every way out;
  a switch gives it and the resumed thread takes it again. **A new function that changes the run state is an
  entry, and an entry is never called from inside another** (split it: a marked wrapper and a `_held` part);
  **nothing waits for the kernel lock with it held** (`let_the_lock_go_once` gives it up first), and nothing
  called from inside it may come back into the scheduler. `/proc/schedlock` counts what breaks those rules:
  `unmarked_changes`, `nested_entries`, `lock_order_breaches`, `lock_stuck` (all 0
  under a browser and after a boot). `minikern.onelock` was the control until the old loop was removed (2026-12-28). A kernel that hangs at boot is
  got round by booting a kept image through U-Boot (`tools/hil/uboot_trial.py minikern.bin.prev-<x> ""`).
- **No kernel lock across a thread switch** (2026-12-28, plan K4.2 stage 2d; the only way since the same day: the old scheduling loop,
  `minikern.onelock` and `minikern.switchheld` are removed, and the way back is the commit before;
  `docs/kernel/locking.md` has the rules). A thread gives the kernel lock up before it switches away and takes it
  back when resumed; a hart between threads holds none, and one turn of its loop is one hold of the scheduler's
  lock, handed across the switch. **What this asks of new code:** scheduler state read from a timer interrupt or
  any path that holds only the kernel lock is read inside an entry (`SCHED_ENTRY`); nothing long, and nothing
  that sleeps or frees, is called from inside one; a hart never waits for the kernel lock with a process's
  table loaded. `/proc/schedlock` says the mode (`lock:`) and counts `resumes_that_took_the_kernel_lock`,
  `loop_kernel_lock_takes`, `unload_waits`; `SCHED LOCK STUCK` on the console is a hart that waited two seconds
  for the scheduler's lock. A trial boot without touching the board's files: `tools/hil/uboot_trial.py <image> "<options>"`
  (U-Boot, `fatload nvme 0:1 0x82000000 minikern.bin`, bootargs plus the option, `booti`). The stress
  for it: `exitrace`, `racestress`, `closing_test`, `futex_test`, `pollwait_test`, `pthread_test`,
  `unixfd_test`, `vforkexit` in a loop.
- **`/proc/usb`: what is on the USB, a line a device** (2026-12-29, plan K10.1): where it is plugged
  (`port 1.1`: root port, then each hub's port), `vendor:product`, its speed and its kinds (its interfaces'
  classes by name, `core/usblist.h`). Filled when the ports are looked at, which is still once, at boot:
  **hot-plug is not built yet**, and the driver has control and interrupt transfers only (a camera or a sound
  card needs isochronous ones). A configuration is read up to 4,096 bytes (a webcam's is over 2,000) and asked
  for up to three times, the third after 100 ms (a Logitech C922 babbles at it one boot in two; why is not known).
- **An xHCI wait names the event it waits for** (2026-12-29, the first step of hot-plug): a command's
  completion, or a transfer's on one endpoint of one slot (`core/usbevents.h`); another endpoint's transfer or a
  port's change that arrives meanwhile is kept in order for `xhci_poll`. Before, any transfer event answered any
  wait, which is right only while nothing else is in flight. **A babble or a transaction error halts the
  endpoint as a stall does** (`halts_the_endpoint`): unrecovered, every request after it timed out, two seconds
  each. `test/hid_qemu_test.sh` (root ports and `HID_THROUGH_HUB=1`) is the test for both.
- **xHCI bulk transfers, and waits that let the kernel lock go** (2026-12-29, K10.1): `xhci_bulk_open` and
  `xhci_bulk` (one transfer of up to a page, waited for; a stall is KERR_PIPE with the controller's side running
  again). After `xhci_waits_unlocked` a wait polls with the kernel lock let go (`irqwait_poll`), and operations on
  the controller are one at a time (`xhci_bus`); before it every wait spins, as the boot needs. The poll and a
  wait may each meet the other's events: two queues (`kept_events` for the poll, `kept_for_waits` for waits).
  Nothing calls `xhci_waits_unlocked` yet (the boot spins). **The disk layer knows one disk** (`kernel/disk.c`):
  a second one is new work there.
- **`usbdisk`: a USB mass-storage device as a disk** (2026-12-29, K10.1; `kernel/usbdisk.h`, `core/usbstor.h` for
  the bytes, `usbdesc_storage` for the interface). The first storage device found at boot gets its bulk
  endpoints, is asked who it is and how big (TEST UNIT READY until it passes, each failure asked about with
  REQUEST SENSE, which also clears a unit attention) and is read and written a page a command. `/proc/usbdisk`
  says what was found and how it has gone. On the board: a Memorex flash drive at SuperSpeed, 60,506,113 blocks,
  block 0 read. Its volumes join `/proc/volumes` as `sda1`, `sda2` (`disk_add`: one disk that came after the
  boot's own, listed and mountable by name, never mounted by itself). A mount point must be `/volumes/<one name>`:
  the refusal first read as "no FAT12" was a mount asked at `/tmp/usb` (the FAT code reads FAT12).
  **Three things only the real stick showed (2026-12-29), none of them in QEMU:**
  - *It refuses SYNCHRONIZE CACHE* (sense 5/20/00, no such command: it keeps no cache). `usbdisk_flush` takes that
    answer as success and does not send the command again; before, every table and format ended in "the disk did
    not answer" with all its blocks written.
  - *One command at a time* (`take_the_turn`). A command is three transfers over buffers the driver keeps, and once
    waits let the kernel lock go two threads can be in the driver together: with both volumes of the stick mounted
    and written, the commands' steps interleaved and the stick stopped answering (51 failed commands, every write
    "timed out"). `/proc/usbdisk` counts `waited_for_a_turn`. `disktool_qemu_test.sh` now writes both volumes at once.
  - *A disk command may take long.* `xhci_bulk` waits thirty seconds once threads run (two at boot), and a transfer
    that never answers is abandoned (Stop Endpoint, Set TR Dequeue) so the next starts clean. What is still not
    built: the transport's reset recovery (the class reset and both halts cleared) after such a silence.
  **FAT reads a range where it lies** (`fat_read_at_op`): the mount had only whole-file reads, right for `/boot`
  and wrong for a stick, where a file above 16 MiB could not be opened at all ("File too large").
  **Speed (2026-12-29).** A page a command moved 384 MiB there and back in 695 s. Now a command carries up to
  64 KiB (`XHCI_BULK_MAX`: one TRB from an aligned run, `xhci_dma_run`) and FAT's chain walk resumes from where it
  last got to (`fs->walk`; every read and append walked from the file's first cluster): a 32 MiB FAT file reads
  in 4 s, 64 MiB in 5 s on a volume made since. **`fat_mkfs` starts the clusters on a cluster's boundary**
  (`align_the_clusters`, as mkfs.fat does): a volume is cached in 4 KiB blocks, and a data area between two of them
  made every page two partial blocks, each read before it was written. **Whole blocks that are not cached go
  straight to the device** for a FAT mount (`bcache_set_direct_runs`), so a file's data does not push the tables
  out of a sixteen-block cache. **A new cluster a write fills is not zeroed first** (`fat_take_cluster_as`): the
  table code zero-filled every cluster it gave, 512 bytes at a time through the cache, and the data then went over
  it, so each block of an appended file was read, zeroed and written twice; only a cluster that begins before the
  write (a gap) or belongs to a directory is zeroed now. The end of a chain is found by the file's size
  (`end_by_size`) where each append walked it all. **A stick's FAT flushes a second behind** (`fatmount_flush_later`,
  never `/boot`): every write had ended in a full flush. With these 64 MiB writes in 8 s on the board (was 46 to 68)
  and reads in 5 s. `/proc/volumecaches` shows each mounted volume's cache (found, read, written, direct):
  it is what showed the cause after three wrong guesses, and `disktool_qemu_test.sh` checks `direct` there.
- **Scan and repair from a tool** (2026-12-29, K10.10; Matt's words: like ScanDisk). `check <volume>` and `repair
  <volume>` on `/proc/diskctl`: a mounted volume is examined where it is, one that is not is mounted for the time;
  what the system stands on is only scanned (KERR_PERM for a repair). XFS goes to `xfsmount_check` and
  `xfsmount_repair` (the live check and repair there already were), FAT to the new `fat_check` (`core/fat/fat_check.c`):
  the table's copies compared, every chain walked from the root with a bit a cluster, sizes against chains, lost
  clusters, the free count; with `fix` each put right the plain way. `fat_check_test` breaks an image six ways with
  the driver's own table code and has `fsck.fat` judge the repair, on FAT16 and FAT32. While one runs
  `/proc/diskctl` says `progress <thousandths> <what>` (the XFS repair tells through `xfs_repair_watch`, pass by
  pass; FAT by clusters), and after it `report <what was found>`.
- **What a defragmenter needs of the kernel** (2026-12-29, K10.11; the rewriting itself is Disk Utility's).
  `/proc/diskmap` (written "<cells> <a path on the volume>", then read): the XFS volume cut into that many equal
  parts, a digit 0 to 9 for how full each is, from the free-space trees (`xfsmount_space_map`). `/proc/fileruns`
  (written a file's path, then read): how many runs the file lies in and where the first 128 are
  (`xfsmount_file_runs`). **`fallocate` with FALLOC_FL_KEEP_SIZE on an XFS file is a word to the allocator**
  (`xfs_expect_size`, one file at a time, in memory): the file's next runs are placed in the smallest free extent
  that holds *all that is still to come* (`fs->place_for`, `best_fit_for`), where the allocator otherwise takes
  the smallest that holds one request of at most 64 blocks, and so fills every small hole first: a defragmenter's
  copy came out in as many pieces as the file it copied. A hole's block (`xfs_fill.c`) now asks for the block
  beside its neighbour before or after it. `disktool_qemu_test.sh` makes six holes and checks a hinted copy lies
  in one run. Seen on the way and left: a file's new data blocks are zeroed before the data is written over them
  (`zero_blocks`, `fill_block`), which is every block written twice; XFS on the stick wrote 240 MiB in 349 s.
- **A keyboard or mouse plugged in while the system runs** (2026-12-29, K10.1; Matt: "I cannot plug in keyboard
  without restart"). `/dev/hid` and the usbhid thread are there with no keyboard at boot too (they were made only
  when one was found). `hiddev_usb_came` takes a new device as boot does (`take_device`); an interrupt pipe can be
  opened after the poll started and reuses the entry of a device that left (`spare_pipe`), and its transfers are
  queued by `xhci_interrupt_start` **after** the configuration and the boot protocol, never at the open: an
  endpoint asked before its device is configured answers for nothing and halts. A device that leaves has its
  pipes let go and a held key brought up (`let_go_of`: an empty report). `hidplug_qemu_test.sh`, on a root port and
  with HID_THROUGH_HUB=1 in a hub's port.
- **Hubs behind hubs, and SuperSpeed hubs** (2026-12-29, K10.1; Matt's bench: an Acer hub in the board's port with
  a stick, two sound devices and a Bluetooth dongle on it). A device keeps its `tier` (hubs above it); routes and
  the rescan work at any depth (five, a route string's limit); a full-speed device behind a full-speed hub
  inherits the translator that reaches that hub; a hub pulled out takes what was behind it
  (`drop_with_what_is_behind`). A USB 3 hub is two devices: its SuperSpeed half answers descriptor type 0x2a
  only, needs SET_HUB_DEPTH, and its port status word has other bits (bit 9 is power, not low speed), so
  everything behind it is SuperSpeed and a port that runs (enabled, link U0) is not reset. QEMU's hub is full
  speed: the SuperSpeed half is proved on the board only. The device table holds 16.
- **Several USB disks** (2026-12-29, K10.1): `usbdisk` keeps USBDISK_MAX (4), each with a number that is its
  name's letter (`sda`…`sdd`); the registry keeps as many late disks (`disk_remove(d, …)`), a disk's place and
  volume slots reused by the next. One command at a time over all of them still (one turn). A disk pulled with
  files open keeps its number (`usbdisk_keep_number`) so the newcomer cannot be read through the old volumes.
  `twodisks_qemu_test.sh`.
- **USB sound** (2026-12-29, K10.2): `kernel/usbaudio.c` makes the first device with a 16-bit stereo playback
  stream `/dev/pcm1` (`pcmdev` holds two outputs). Isochronous pipes (`xhci_isoch_*`): a packet a TRB, never
  waited for; the usbaudio thread copies a millisecond of the ring into each, eight ahead, and the periods are
  counted from what the controller finished. `usbsound_qemu_test.sh` finds the tone in what QEMU's usb-audio was
  sent. Two devices at once (`/dev/pcm1`, `/dev/pcm2`: a Sound Blaster and a headset on the board); the thread
  is real-time (41), because at an ordinary priority the endpoint ran dry. The output is chosen in System
  Settings, Sound: it writes soundd's `-d` into `/etc/conf.d/soundd` and restarts the server, which falls back to
  the jack when the device named is not there.
- **USB microphones** (2026-12-29, K10.2): each sound device's recording stream is `/dev/mic<place>`, read like
  a `/dev/pcm` (same ioctls and ring; the count is of periods recorded; `pcm_port.capture`). Three places
  (`/dev/pcm1..3`, `/dev/mic1..3`), taken in the order the devices are found, so a webcam plugged in shifts a
  sound card's number. 16-bit in one or two channels, given as stereo; a stereo setting is preferred. Two
  things the board taught: an asynchronous sound card's **feedback endpoint** is an isochronous IN endpoint of
  three bytes in the *playing* interface and must not be taken for a microphone (`EP_USAGE_FEEDBACK`); and a
  webcam's configuration is over 2,000 bytes with its microphones last, so 4096 are read. `xhci_isoch_received`
  gives each incoming packet's length. QEMU's usb-audio does not record: `tests/audio/pcmrec` on the board.
  A device's own name is read from its product string (`usbaudio_name`, `name:` in `/proc/usbaudio`), and
  System Settings shows it. **The output is chosen by the device's ids, not its number**: Settings writes
  `-u vvvv:pppp` into soundd's options and soundd asks `/proc/usbaudio` where that device is now
  (`userland/soundd/src/usbout.c`), so a webcam plugged in or out no longer sends the sound to the jack.
  Not yet: nobody reads the microphones but that tool (soundd has no capture path), the feedback endpoint's rate
  is ignored.
- **A disk is mounted when it is opened, not when it is plugged in** (2026-12-29, Matt: "It should be mounted but
  on first open. We don't want this to be security concern... Mounting only on intentional opening in files or
  desktop"). The kernel no longer mounts a USB disk's volumes when it comes; `mount <volume>` written to
  `/proc/diskctl` mounts one under `/volumes` by its label (its name when two share a label), and is no error for
  one mounted already. The desktop shows an icon for every removable volume with a filesystem, mounted or not
  (`launch_removable`); one that is not starts `rio-disks -open <volume>`, which asks for the mount and then
  starts Files there. Files lists them under Volumes from `/proc/disks`, because **the kernel's `/volumes` has no
  entry for what is mounted in it** (a gap: `ls /volumes` is empty with two disks mounted there).
- **What the browser's start taught about long holds** (2026-12-29, K4.2; measured with `/proc/klocklong`, step
  tags and `tests/userland/lateness`): (1) a **print under the scheduler's lock** is 9.7 ms at the console's
  speed with every hart that needs the run state behind it; the "LOST DEADLINE" report is kept for
  `/proc/schedlock` now, and was false besides (a deadline that has come, or whose hart is in its tick, is not
  lost: `timer_serving_of`). `/proc/schedlock` has the lock's longest hold and the entry that made it. (2) the
  **video unit's power domain** was waited for with a 36 ms spin at the first open after each boot; it sleeps
  (`vpu_jh7110_set_wait`), and a second opener is refused while the first starts it. (3) **mapping a large
  uncached area into the kernel** is 3.8 µs a page; others are let in every 64 pages. (4) the GPU's page tables
  are past the caches: their valid entries are recorded beside them, not asked of them. Step tags added for a
  long hold's trail: an open (0x2111 to 0x2119), the tick (0x2141 to 0x2145), the unit's start (0x2150 to
  0x2154), after an area's flush (0x2190 to 0x2194). (5) the 14.9 ms hold that no tag named was the **video
  unit's memory of the film before being zeroed** for the next (`vpu_pictures.c`, memory past the caches); it is
  zeroed in pieces with others let in. It was found by two additions to `/proc/klocklong`'s trail: **where the
  hold was let go** (the last entry, an address) and **who asked for the wait** it ended in
  (`klock_note_waiter`, at the top of the scheduler's waiting entries).
- **A real-time thread just woken interrupts one busy hart** (2026-12-29, K4.2). `preempt_for_rt` marked every
  hart running something less important and then poked only *idle* harts, so with all four in programs the
  thread waited for one to trap by itself: up to 30 ms. Now a hart with nothing to run takes it; otherwise the
  one hart running the least important thread is marked and sent the interrupt (`poke_one_hart`).
  `/proc/schedlock`: `rt_wake_preempts`. The kernel's own real-time threads (keyboard, USB sound, USB camera)
  wake every 2 ms, so under a full load this is some 2,000 interrupts a second: what real-time means, and a
  reason to make those threads wake less often.
- **Bluetooth is a transport here and nothing more** (plan K10.5): `kernel/usbbt.c` gives a USB dongle's HCI as
  `/dev/bluetooth` (a read is one whole packet led by its kind, a write likewise); the stack is a program's. Events
  and data come through **listened-to pipes** (`xhci_bulk_listen_open`: a bulk IN endpoint kept in flight like an
  interrupt one, because a waited bulk transfer would hold the bus for its thirty seconds), reassembled by
  `core/hcistream` from the dongle's own length fields, each checked. The usbhid thread takes every controller event;
  reports that are no keyboard's go to `usbbt_report` (wired in `main.c`). One configuration read for every USB class
  driver now: `usbconfig_read`.
- **The JPEG unit** (K10.12, 2026-12-30): `drivers/jpu_jh7110.c` (power, clocks, resets; it shares the video
  decoder's power domain) and `kernel/jpudev.c`. **The unit does not read a JPEG's headers**: it decodes only the
  compressed data from a bit position it is given, so `core/jpeghdr` reads the headers and `core/jpuplan` works out
  what the registers are told (both pure, host-tested). Tables are always loaded (the standard's where a camera left
  them out). `/proc/jpu` says what it has done; **reading `/proc/jputest` decodes a pattern picture and compares it
  with a software decoder's** (within one level; 0.18 ms for 64x48 once the unit is on, 55 ms the first time, which is
  the power domain coming on). **`/dev/jpeg-decoder`** (`kernel/jpunode.c`): a write is a JPEG and decodes it,
  `JPEG_DECODER_INFO` says what came of it, reads take the picture (luma, then Cb and Cr side by side). The stream is
  memory past the caches; **the picture is ordinary cached memory, synced for the unit when taken and dropped from the
  caches after each decode** (read past the caches a 1080p picture took 69 ms to hand out, so 7.9). A camera's 720p
  picture decodes in 5.4 ms and its 1080p in 10.3, within two levels of a software decoder's everywhere
  (`tests/video/jpegdec`). **`JPEG_DECODER_SCALE`** has the unit scale by 2, 4 or 8 each way itself (`jpu_plan_scale`;
  the slice registers keep the whole picture's height, or the unit never finishes): a 1080p picture then comes as
  960 x 540, within one level of a 2 x 2 mean of the whole one, and is read in 1.8 ms. A program's decode sleeps a
  fifth of a millisecond at a time while the unit works, so others have the processor and the kernel lock; the
  check at boot spins. One decode at a time: a second caller meanwhile gets `KERR_BUSY`.
- **One hart at the cache controller's flush register at a time** (2026-12-29): `ccache_flush_range` takes a lock
  of the controller's own for a few lines at a turn. The kernel lock used to keep the harts apart there without
  anybody having meant it to; with the areas' flush made outside that lock two harts can be at the one register.
  (Whether a write there can be lost was not proved: the dashes Matt saw in the WebCam window had another cause
  too, the program drawing into the window's pixels in two steps. The lock is kept as the safe reading.)
- **A timer tick taken in a program without the kernel lock** (2026-12-29, K4.2; **the default since 2027-01-01**,
  `minikern.tickheld` is the control and `minikern.freetick` means nothing now):
  `trap.c` `a_tick_without_the_lock` asks the scheduler (`sched_tick_free`): the timer's own part
  (`timer_tick_quietly`, nothing when a beat's hook is due), the timer armed, and whether anything is wanted of
  the thread, under the scheduler's lock; then the program goes on, or the way back alone is made under the
  kernel lock. Made the default after an hour of stress with it and `minikern.plainreturn` on (867 rounds of
  `mapguard`, `faultrace`, `flock_test`, `pollwait_test`, `unixfd_test`, `fastcalls_test`, `vdso_test` beside
  programs starting: no failure), four boots of the Go gate with it alone (40 of 40 each). What it gives, measured
  six times: an ordinary sleeper under a browser wakes within 15 ms where it took 41 (a sleeper is woken by a
  tick). Nine ticks in ten go the short way. (A gain for a film in Firefox was also written here that night and
  was wrong: measured once the browser had settled, the film is the same either way.) `minikern.plainreturn`, which rests on the same look, **is still off**: its one unexplained gate
  failure of 2026-12-28 has not been found, and with the tick free it adds nothing that two runs can tell.
- **USB cameras keep their rate in dim light**: `usbvideo.c` tells the camera terminal's auto-exposure priority
  0 at each start (a C922 sent 15 pictures a second at dusk and 29 after). **A sound device's microphone is
  chosen and unmuted** when the device is taken (`usbaudio_capture_controls`: the selector and feature units
  between the stream's terminal and its input; a C-Media device recorded zeros until its selector was set).
- **An area's cache flush runs with the kernel lock let go** (2026-12-29, K4.2). `kernel/areas.c`'s `flush` is
  the areas' port: a store to the cache controller a line, of memory the caller holds. Under the film it was
  460 holds a second (the display server's "fresh" requests). The lock comes back the same call's
  (`klock_hold_syscall_now`, then the tag again). Measured before and after in `docs/kernel/locking.md`.
- **An event goes to its owner, never dropped** (2026-12-29). Three takers read the controller's event ring: a
  waiter (`await_event_until`), the keyboard thread (`xhci_poll`), and the sound and camera threads
  (`sort_new_events`). A command's completion met by either of the last two was thrown away, and its sender
  waited two seconds for nothing ("command type 16 got no completion", seen on the board while a hub's stalled
  request was recovered). `keep_for_its_owner`: a report's or a port's event to the poll's queue, a command's
  completion to the waiters'. A new taker of events must end in that function.
- **USB cameras** (2026-12-29, K10.3; Matt: "just do UVC video driver there built in"). `core/uvc` reads a
  camera's formats (MJPEG, YUY2), builds the probe/commit block and puts pictures together from payloads (the
  FID bit starts one, EOF ends it, an error bit or a lost piece drops it); its test's fixture is a Logitech
  C922's real 2,503-byte configuration. `kernel/usbvideo.c` is `/dev/video0`: **our own interface, not V4L2**
  (`VIDEO_LIST`, `VIDEO_SETUP`, `VIDEO_START`, `VIDEO_STOP`, `VIDEO_STATUS`; `read` blocks for the newest whole
  picture). The camera names the bytes a microframe it needs and the endpoint's smallest setting that carries
  them is chosen, up to **three transactions a microframe** (`xhci_isoch_open_wide`: at high speed the extra
  transactions are the endpoint context's max burst, and the Isoch TRB's TLBPC says how many the burst has; a
  packet's buffer is then a page). 64 packets may be in flight (a microframe is 125 µs and the thread looks
  every 2 ms). On the board: 640x480, 1280x720 and 1920x1080 at 28 to 29 a second, none dropped.
  `/proc/usbconfig` (root: write "<device> <offset>") dumps any device's configuration, which is how the C922's
  was read. QEMU has no UVC device: board only, `tests/video/camgrab`. Not yet: a second camera, controls
  (brightness, focus), still-image capture by the class's own method.
- **Safely remove, automount, and a pull in use** (2026-12-29, K10.9; Matt's words). A disk that comes has each
  volume with a known filesystem mounted under `/volumes` by its label (`diskctl_automount`). `eject <disk>` on
  `/proc/diskctl` syncs, unmounts its volumes (KERR_BUSY with a file open) and flushes the device; the disk then
  reads `ejected` in `/proc/disks` until something of it is mounted. A disk pulled with a volume mounted is counted
  in `/proc/diskctl` (`pulled-in-use <n> <model>`): displayd watches the count and opens Disk Utility's warning.
- **USB devices come and go** (2026-12-29, K10.1; `xhci_rescan`, the `usbwatch` thread in `main.c`). Once a second
  every root port and every port of a hub on one is looked at: a device no longer connected is dropped (Disable
  Slot, its pipes dead: a transfer answers `KERR_NODEV`, its entry and its bulk pipes' rings free for the next),
  one connected at two looks running is enumerated. The class drivers are told after the bus is let go (they take
  it to open pipes): `usbdisk_attach` and `disk_add` for a storage device, `usbdisk_gone`,
  `volumes_umount_lost` and `disk_remove_late` when it goes. **A disk pulled with a file open stays listed**, every
  read and write failing, until the file closes; a disk that comes meanwhile waits, because the old volumes read
  through the same driver. From the thread's start a transfer's wait lets the kernel lock go
  (`xhci_waits_unlocked`; `minikern.usbheld` is the control). `/proc/usb` follows. Not yet: keyboards and mice
  that come later (taken at boot only), hubs behind hubs, the pages of a device that left (kept, about 20 KiB a
  plug). `test/hotplug_qemu_test.sh` (QEMU: root ports only).
- **The volumes are a pool, the disks a list** (2026-12-29, `kernel/disk.h`). A volume keeps its number while it
  lives; one dropped leaves a gap (`disk_volume`, `disk_volume_info` are NULL there), so a mounted volume is not
  renumbered when another disk's table changes. `disk_count`/`disk_facts_of` list the disks, `disk_volume_place`
  says where a volume lies and gives it as a device of the disk's sectors, `disk_reread` takes a rewritten table
  up (a partition found where it was keeps its volume; KERR_BUSY when a mounted one would go).
- **Partition tables and filesystems are made here** (2026-12-29, plan K10.7). `core/parttable.h` writes a DOS
  table or a GPT (both copies, CRCs, the protective table) from a list of partitions and retypes one entry in
  place; `fat_mkfs` makes FAT16 below 512 MiB and FAT32 above; `xfs_mkfs` makes a v5 XFS (4 KiB blocks, four
  groups, finobt, inobtcount, bigtime, ftype; no rmap, no reflink; the log as `mkfs.xfs` leaves it: zeroes and one
  unmount record of cycle 1, because an all-zero log reads as cycle 0 and `xfs_repair` then finds the metadata
  not behind it). The root inode is where `xfs_repair` computes it (96). 512-byte sectors only for XFS; least
  sizes 300 MiB (XFS) and 4 MiB (FAT). `mkfs_test` has `sfdisk --verify`, `fsck.fat` and `xfs_repair -n` judge
  them as made and after this kernel's writers filled them.
- **`/proc/disks` and `/proc/diskctl`: the kernel's side of a disk tool** (2026-12-29, K10.7; `kernel/diskctl.h`,
  `core/diskcmd.h`). The first lists every disk and volume; a line written to the second (root's) rewrites a table
  (`table sda gpt`, or with the partitions named, each `<first>+<sectors>:<x|f>`) or makes a filesystem
  (`format sda1 xfs LABEL`). **The refusals are the kernel's**: the root's volume and the boot's are never
  formatted, and a new table must name each of them and every mounted volume where it is, in a table of the
  same kind (KERR_PERM, KERR_BUSY); a disk with more than four partitions is not rewritten (KERR_NOTSUP). A
  format also records the kind in the table's type. `PROCFS_WRITE_MAX` is 192 for the table line.
  `test/disktool_qemu_test.sh` runs all of it on a virtual stick and has the host's tools judge the stick.
- **The sleepers' deadlines are the scheduler's lock's** (2026-12-28). `sched_arm_timer` works its answer out
  under it (it takes it when its caller does not hold it): `earliest_deadline` reads the heap and drops stale
  entries, and since stage 3 a thread enters a deadline without the kernel lock. Read under the kernel lock
  alone, harts armed late and a film ran at 100 to 400 frames of 600.
- **A futex wait with no kernel lock, asleep or awake** (2026-12-28, plan K4.2 stage 3 steps 1 and 2; **the
  default since 2026-12-29**, `minikern.waitheld` is the control that turns it off; the old opt-in word
  `minikern.waitfree` now means nothing). Made the default after an hour of the stress on each: 151 rounds
  against 149, no failure, no stuck lock or order breach, and no ping lost while either ran. A private `FUTEX_WAIT`, timed or not, is made in the trap handler's short way:
  expect, read the word, sleep under the scheduler's lock (`sched_futex_wait_user_free`), and return to the
  program without the kernel lock when nothing is wanted of the thread. **A short call may sleep now**: after
  it the hart may be another one (`answer_without_the_lock` asks again), and a call that must be finished
  under the lock asks with `trap_finish_under_the_lock` (its answer is already in the frame; `fastcall_finish`
  notes an interrupted wait for its restart, as `on_user_trap` does on the long way). `/proc/schedlock`:
  `futex_waits_without_the_kernel_lock`, `futex_waits_finished_under_it`.
- **A futex wait expects the key it will sleep on** (2026-12-28). Stage 2e made the wait three steps, and the
  first step named the futex by the caller's address; a shared futex in an area sleeps on the area's key
  (`area_key`), so the sleep saw that what was said no longer stood and did not happen: **every wait on a shared
  futex returned at once as woken**, from 80c9d16 until the fix. libui's one-second wait for its window took no
  time and no native program got a window. `sched_futex_expect_keyed` for those; `tests/areas/areatest.c` holds
  the check (a wait nobody wakes lasts its timeout). **The Go gate, the film and the stress programs open no
  native window**: after a change to futexes or areas, run `tests/areas/run_on_board.sh` and open one.
- **`/proc/sensors`: every temperature sensor, a line each** (2026-12-28, for the task manager, plan E4.20):
  `<name> <now> <lowest> <highest> <what it is>` in millidegrees (`core/sensorlist.h`). `soc` is the JH7110's
  own; `nvme0` is the drive's composite temperature and `nvme0.1`..`nvme0.8` the sensors it reports, from its
  SMART / Health log page (`nvme_temperatures`: Get Log Page 02h on the admin queue, **behind the I/O path's
  lock**, asked at most once in five seconds because the command's wait lets the kernel lock go). The board's
  drive (TS128GMTE110S) reports the composite one alone. `/proc/thermal` stays the SoC's.
- **Two interfaces under one set of sockets, and the second Ethernet port** (2026-12-31, plan K11.1).
  `core/net`: every card is a `struct netif` of its own (device, hardware address, IPv4 address, neighbours, DHCP,
  routes); what programs hold (UDP ports, echo identifiers, registered protocols, the local queue) is kept once, in
  the first, which the others name as their `stack` (`net_attach`). A packet leaves by `net_way_out`: a source that
  is one interface's address goes out by that interface (so a TCP answer goes back the way the question came),
  otherwise the most specific route wins, the interface asked on a tie. **A function that reads a port table reads
  `nif->stack`'s; one that sends must expect to leave by another interface than it was called with** (the payload is
  moved to that one's buffer in `ipv4_emit`). `netlinks_test`. The driver (`drivers/dwmac.c`) is an instance a
  controller: `dwmac_init` takes the port with a cable at boot (eth0), `dwmac_second_open` starts the other (eth1)
  without waiting for a link, with its interface select (`starfive,syscon`) and transmit clock source
  (`assigned-clock-parents`) from the tree, and the `ethwatch` thread asks `dwmac_second_carrier` once a second:
  a cable that comes gets the MAC set to what was agreed and DHCP asked (`knet_second_cable`), one that goes
  takes the address with it. `ifconfig`, `/proc/net/dev`, `/proc/net/arp` and netlink list both (eth1 is index 3).
  `minikern.oneport` is the control (one interface, as before). Not there: a set address for eth1 (DHCP only),
  eth1's own multicast groups and IPv6 for sockets (they are the first interface's), changing eth1 by netlink,
  and a cable plugged into either port after a boot that found none in both (no controller is then driven at
  all). A UDP socket bound to no address answers from the address of the route back,
  which with two default routes may not be the one it was asked on (TCP keeps its address).
- **Which interface is preferred, and Wi-Fi as wlan0** (2026-12-31, plan K11.3; Matt: wire above Wi-Fi, of two
  wires the one plugged in last). `struct netif` has `metric` (the lower wins between interfaces that reach a
  place equally well; a more specific route still wins first) and `no_carrier` (nothing leaves by it). The values
  are `kernel/net.c`'s: 100 for the wire plugged in last, 101 for the other, 600 for Wi-Fi. The Wi-Fi adapter's
  network is a third interface, `wlan0` (`knet_carry_over` attaches it, `knet_carry_back` empties it), with its
  own DHCP address; it no longer takes eth0's place. `ethwatch` follows both wired ports (`dwmac_carrier`,
  `dwmac_second_carrier`); a link seen gone counts at the second look. **The set address (`minikern.ip=`, a
  manual one) is the computer's, not a port's**: eth0 holds it while eth0 has a cable; with the cable out and
  the adapter told to keep the address, wlan0 holds it and eth0 holds none; it goes back when the cable does
  (`settle_the_set_address`). So two interfaces never hold it at once, and a board with no wire answers where
  it always did. The resolver programs are told is the preferred interface's (`knet_resolver`). An open TCP
  connection keeps the address it has: one made from wlan0's leased address does not move to a wire.
- **`/dev/gpio`: the 40-pin header's pads for programs** (2026-12-31, plan K11.7). `kernel/gpiodev.c` over
  `gpio_jh7110`: a pad made an output or an input, written, read, released, and the whole header reported in one
  request (`GPIO_IOC_*`, RIO's own; `userland/gpio` is the library and the `gpio` tool, and its `abi_test` holds
  its copy of the layout to the kernel's). **Only the pads in `core/vf2_header.h` are given, to anybody**: the
  table is the header and nothing else, and `vf2_header_test` holds it against the device tree's own pin groups
  (the power chip's bus on 19 and 20, the SD card, PCIe, the monitor's line, the sound output) and against the
  console's two pads, which are listed and not given. A pad a descriptor drives is its own until released, and
  **is made an input when that descriptor goes**: a program that ends leaves nothing driven. `GPIO_IOC_LEVELS`
  answers every header pad's level in one request (a listener's loop: about 97,000 a second from a program, so a
  serial line to 19200 baud and a clocked one to some 20 kHz); `GPIO_IOC_SPI0` gives positions 19, 21, 23 and 24
  to the SPI controller with the signal numbers of the device tree's spi0 group, for `/dev/spidev0.0`. Not
  there: pull-ups and pull-downs, interrupts on an edge, sampling in the kernel with its own clock (what faster
  lines need), and I2C0 and PWM given their pads back once a program took them.
- **A pre-emption without the kernel lock, behind `minikern.freepreempt`** (2027-01-01, K4.2 stage 3;
  `after_a_free_tick`, `sched_poke_free`, `a_poke_without_the_lock` in `trap.c`; **off**). A thread taken off its
  hart in its program takes the kernel lock to leave and again when it is resumed (13,800 resumes a second under
  a browser starting a film, a third of the lock's takes). With the option it gives the hart up under the
  scheduler's lock alone, from a free tick or a poke, and resumed takes none. Sound as far as tried (the gate's
  40 checks, `faultrace`, `flock`, `mapguard`, `pollwait`, `unixfd` three rounds, 350,000 such pre-emptions, no
  lock-order breach). **No gain shown yet**: a settled film in Firefox is 4% of frames dropped with it and
  without. (It was first written down here as making the film worse: that came from runs counted while the
  browser was still starting, whose spread is larger than any difference. **A measurement of a browser starts
  after the browser has.**) Not tried: the sleeper's lateness with it, an hour of stress.
- **Hibernation, made whole again on today's system** (2027-01-01,
  `refs/minikern/2027-01-01-hibernation-on-tonights-system.txt`). Tried for the first time since 2026-12-23, it
  failed six ways, each at something added since, and each is fixed:
  - *Refused after file activity*: the page cache's clean pages were counted as memory in use. After the sync
    both caches give every clean page back (`hibernate_ports.give_up_the_caches`).
  - *USB did not come back*: the hot-plug watcher enumerated the ports at the same moment as the restore's
    restart. It stays out until the restart's enumeration is through (`restarting` in `xhci.c`; a look already
    on the bus is waited for), and the restore tells the drivers of what is no keyboard and no disk that every
    device went and came (`take_from_the_other_drivers`, `offer_to_the_other_drivers`).
  - *A holder that was frozen missed "went" and "came"*: `/dev/bluetooth` says "gone" once to a holder that was
    not told, whatever came since (`left_unsaid`); `wifid` asks `/proc/usbwifi` what is there before it waits
    for a "came". **A new driver that hands a device to a program must make a device's leaving something the
    program cannot miss.**
  - *The vDSO's clocks ignored the restore*: the clock page carries what a restored kernel adds to the counter
    (`vvar.counter_offset`, read by `vdso.S`; `vdso_note_offset`). Without it programs' monotonic clock fell
    back to the time since the reboot and a wall clock set after a restore stood still.
  - *The wall clock is behind by as long as the machine was off*: `/proc/hibernate` counts `restores`, and
    `timesyncd` sets the clock again when the count changes.
  - `/hibernate` on the board is 4 GiB (it was smaller than the memory in use).
  At the end: hibernated to power-off with a window open, switched on by the relay, and the Go gate's forty
  checks pass on the restored system. Seen once and not explained: displayd composing on a processor after a
  restore. **Whatever is added to the machine is tried through a hibernation too**, or the next one finds it.
- **What a path led to is kept, and one count forgets it all** (2027-01-01, the file-operations goal;
  `kernel/fschange.h`, `kernel/statcache.h`, "plain opens for reading, kept" in `syscall.c`,
  `docs/kernel/cost-of-services.md`). A `newfstatat` of an absolute path asked before is answered on the short
  way of `fastcall.h` with no kernel lock (2.5 us; Linux 3.0), and a plain `open` for reading finds its file
  from what the last one found (an open and close 16 us, was 70). Both keep by **the path as the program wrote
  it**, read from the program once for the resolving and the keeping both.
  - **Whatever changes what a path, an inode or a mount answers calls `fschange_note()` first.** Today: every
    exclusive hold of a volume (`enter_volume_for`), the page cache's write, truncation and msync, `mount`,
    `umount`. A kept answer stands only while the count is what it was before the answer was looked for.
  - **Nothing reached through /proc, or through a link of /proc's or of another filesystem, is kept**
    (`syscall_links_of_elsewhere`, `xfsmount_is_of_the_disk`): `/proc/self/...` leads each process somewhere
    else, and another filesystem changes without a word here. (The first `stat` cache, pushed an hour before,
    kept such paths: found while the opens were designed, before anything used it.)
  - **The count moves when an exclusive hold is asked for and again when it is let go** (`leave_volume`): an
    answer looked up while a writer waited is void once the writer is done. The last eight path lookups are
    kept with their inodes on the same count (`look_up_lately`, shared holds only).
  - **Lookups under an exclusive hold use the kept names** (`look_up_held`; they walked the directories on the
    disk). So a holder that changes a name forgets that name before it lets go (`forget_the_name`, before and
    after the change), or all of them when a directory moves or goes (`a_directory_moves`): a rename of a
    plain file forgets two names. **A new way to change names under `enter_path_keeping_names` or
    `on_one_volume_keeping_names` must do the same.**
  - `minikern.nostatcache`, `minikern.noopenskept` are the controls; counts in `/proc/trapcost`;
    `tests/userland/keptpaths/run_on_board.sh` is the test (renames, removals, links retargeted, links into
    /proc, appends).
  - **A file read is copied once**, from the cache's page into the program's (`pagecache_read_to`: the cache
    looks at its page again after the program's pages were made ready, since that may give a clean page up).
  - `/proc/primcost` runs the small things every trap does 20,000 times each and says their cycles;
    `kbench ... door` is a call answered without the lock (0.95 us; a call through the lock 3.4; Linux 0.22).
- **`flock`** (2027-01-01; `core/filelock.h` the table, `kernel/flock.c`, `tests/userland/flock`, Linux the
  reference). Whole-file advisory locks of an **open file description** (shared by `dup` and `fork`, gone when
  the description goes: `file_put`, not the first `close`), many shared or one exclusive, a holder's second ask
  changes its own lock; a wait looks again every 10 ms, as `F_SETLKW` does. 128 locks in all. **Only disk files**:
  a pipe, a socket or a device answers ENOLCK (Linux says yes to those; nothing is kept here, so nothing is
  claimed). It was missing, and the sign was silent: Mesa's shader cache locks each entry it writes and drops
  the entry when it cannot, so nothing compiled was kept and every GL program compiled its shaders at every
  start (Firefox's start: 13.3 s to 11.7 s with it). **A call that answers ENOSYS can cost a program its cache
  without a word**: `/proc/callerrors` at 1 shows such calls.
- **`/dev/usbbulk`: a phone or a camera in a program's hands** (2026-12-31, plan K10.4; `kernel/usbbulk.c`, the
  requests in `core/usbraw.h`). A second node beside `/dev/usbraw` (which the pad service holds all day), for devices
  spoken to over a pair of bulk endpoints: control requests, the pair made ready, and transfers of up to 32 KiB each
  way, each waited for with the kernel lock let go (`busy` keeps a second request out meanwhile). One holder, root's.
  **Only a device whose every interface is its maker's own (0xff) or a still-image one (6)** and that no driver of
  the kernel's took; `/proc/usbbulk` lists each such interface with its endpoints, which is all a program needs to
  open one (`usbraw_bulk_interfaces`, host-tested). A stalled endpoint is the program's to clear. The programs are
  QuokkaOS's `mtp`, `adb` and `fastboot`. Not proved on a phone: the tests are the parsers' and the programs' own,
  against simulated devices.
- **A lock for each address space, behind `minikern.spacelock`** (2026-12-31, plan K4.3 steps 4a and 4b;
  `docs/kernel/locking.md` stage 4). The frame allocator has a spinning lock of its own (`kernel/mem.c`,
  interrupts off while held; `/proc/allocator`). With the option on, whoever holds the kernel lock also holds the
  lock of the process it runs as (`klock_set_companion`, found by the page table's root), and a load or store on an
  absent page of a plain private region is served under that lock alone (`uspace_fault_without_the_lock`, offered
  the fault by the trap handler before the kernel lock is asked for). **A path that changes another live process's
  regions or page table must take that process's lock itself**: nothing does today (every call that changes one
  is made for the caller's own process; read 2026-12-31). An hour of stress, `tests/userland/faultrace` and the
  shared-area checks pass with it on. **Off by default, because by itself it gains nothing**: 320,000 fresh-page
  faults a minute leave the kernel lock under a browser and an ordinary sleeper wakes no earlier (the lock is still
  wanted three quarters of the time; the table is in `docs/kernel/locking.md`). It is the ground for the steps
  that take mappings and copy-on-write off the lock.
- **A program started while every thread slot is in use can hang for ever** (seen 2026-12-31, not fixed): one
  thread, asleep on a futex, its other threads never made; the shell that waits for it stops reaping. 512 slots
  (`SCHED_MAX_THREADS`) are reached by a script that starts programs without waiting for them. "all 512 thread
  slots are in use" in the log is the sign. **A stress script waits for what it starts.**
- **The Wi-Fi adapter as an access point** (2026-12-31, plan K11.6). The service (`wifid`) does the joining and the
  key handshake; the kernel carries the traffic: `core/wififrame.c` picks the station index a frame goes to from a
  table of eight (`wififrame_out_ap`; frames to everybody go to the firmware's broadcast index), and takes only frames
  sent to this access point by stations in the table (`wififrame_in_ap`: the air is everybody's). `kernel/usbwifi.c`
  sends a station's frame on to another station or to all (the firmware passes nothing between stations), and is told
  by two writes to `/dev/wifi` (04: an access point is up; 05: a station joined or left). `knet_serve_over` makes
  `wlan0` an interface that asks nobody for an address; only then may it be an output of sharing. Frames held for
  sleeping stations are not built.
- **Internet connection sharing, an address giver, and the firewall** (2026-12-31, plan K11.4, K11.5).
  `core/net/net_share.c`: a packet that arrives on an interface marked `shares` and is not for this host is
  passed out by the stack's `share->uplink` under that interface's address, its port (or echo identifier)
  changed to one of 16384..32767 and its sums kept right (`net_share_takes`, called from `deliver` before
  `is_ours`); an answer on the uplink that matches a conversation held goes back. TCP, UDP and ping only; no
  fragments, no ICMP errors, 256 conversations found by a walk of the table (the first thing to change if a
  profile shows it). `net_dhcpd.c`: the shared interface gives addresses of its own network (.10 up, 32 of
  them) and names itself gateway and the preferred interface's resolver. `net_filter.c`: with the firewall on,
  a TCP segment that opens a connection, or a datagram, comes in only for a port a rule allows; answers to
  datagrams this host sent come back for 120 s (`net_filter_sent_udp` in `ipv4_emit`), the address client's
  port always; over IPv6 by rule only; a shared interface is this host's own side and is not filtered.
  `kernel/net.c` owns the three: `knet_share_start` gives each output 10.42.<n>.1/24 and **refuses an output
  that holds a leased address** (it is plugged into a network that gives addresses already: an address giver
  there would be a rogue one), and the Wi-Fi adapter as an output (no access point yet, plan K11.6).
  `/proc/net/sharing` and `/proc/net/firewall` (`kernel/netpolicy.c`) are how programs read and set both,
  root only, one command a write; nothing is kept across a restart, `/sbin/rio-network` writes
  `/etc/rio/sharing.conf` and `firewall.conf` there at boot. `netshare_test` (15 cases).
- **`minikern.mac=` and `minikern.ip=`: the board's own hardware address and a fixed IPv4 address** (2026-12-28).
  `minikern.mac=aa:bb:cc:dd:ee:ff` replaces the address the firmware gave (`dwmac_use_address`, before
  `dwmac_init`); `minikern.ip=a.b.c.d/n` with `minikern.gw=` and `minikern.dns=` starts the stack with
  `knet_start_static` and asks no DHCP. Both live in `/boot/cmdline.txt` on the board. Why they exist: the ESP
  bridge clones the board's factory address onto its Wi-Fi station (`docs/WIFI_BRIDGE.md`), and with the board
  on a cable to the switch that put one address in two places: the board went unreachable for 5 to 20 s about
  once a minute (44 of 240 one-a-second pings missed; 0 of 180 with its own address). **A flood ping is not a
  loss test here**: echo replies are limited to 32 a second (`NET_ICMP_BURST`); read `/proc/net/dev` instead.
- **A futex wake without the kernel lock** (2026-12-28, plan K4.2 stage 2e; the default since the same day,
  `minikern.wakeheld` is the way back and the control).
  A private `FUTEX_WAKE` that finds a waiter is made from the trap handler's short way under the scheduler's lock
  alone. It rests on the futex wait being three steps (`sched_futex_expect_user` before the word is read, the
  wake's mark, the sleep that then does not happen): **whatever reads a futex word and then sleeps must say so
  first**, or a wake between the two is lost. `/proc/schedlock`: `futex_wakes_without_the_kernel_lock`,
  `futex_waiters_marked_before_sleep`, `futex_sleeps_not_made`. A poke (software interrupt) taken in kernel
  mode takes no kernel lock either, always (`pokes_answered_without_the_kernel_lock`).
- **Pings to the board are lost in bursts, and it is not the kernel as far as its counters say** (2026-12-28):
  a third unanswered under a stress loop, a quarter with the board idle, none a little later; the longest
  lock hold meanwhile 11 ms, no drop counted by the driver or the stack, none lost from the board outward.
  Before blaming a kernel change for "the board stopped answering", ping the other way and read
  `/proc/net/dwmac`.
- **Two things every trap did that it need not** (2026-12-28, `refs/minikern/2026-12-28-what-a-wake-costs.txt`).
  The way back to a program worked the timer's next deadline out afresh each time (1.47 us), because any change
  of any thread's state anywhere threw the hart's answer away: `arming_changes` now moves only for what can make
  an armed answer wrong (the threads wanting a hart crossing two, a deadline entered, a class changed), and
  `sched_arm_timer` returns at once while its answer stands (`the_arming_stands`, a millisecond at most).
  **Whatever else can make a hart's armed deadline wrong must bump `arming_changes`.** And every timer interrupt
  asked every beat hook when it is next due (6.7 us of 10): it asks the kept answer first
  (`housekeeping_if_due`), so **a hook's own "when next" may be read up to a millisecond late**.
- **The lock order is checked** (2026-12-28): a hart that begins to wait for the kernel lock while it holds the
  scheduler's is counted (`lock_order_breaches` in `/proc/schedlock`) and says `LOCK ORDER:` on the raw console.
- **The freezer** (`sched_freeze_all`, plan S1.3): every program's thread pauses on its way back to user mode, where it holds
  nothing (`THREAD_FROZEN`); `sched_first_unfrozen` says who is not there yet, `sched_thaw_all` lets go. Invisible to parents;
  SIGCONT does not thaw and a thaw does not continue a stopped thread; SIGKILL ends a frozen program. Hibernation and the
  display's unplug pause (E2.13) use it. `minikern.freezetest=<n>` cycles it, `/proc/freezer` counts.
- **Hibernation** (plan S1): `/hibernate` on ROOT (made with `dd`, 0600). `minikern.hibtest=<s>` hibernates at that uptime and carries
  on, `+ minikern.hibreboot` reboots to be restored, `minikern.noresume` forgets an image; `/proc/hibernate` reports. The boot checks an
  image right after the root is mounted (`hibresume_try`) and clears its header before it hands over, so a failed restore is an
  ordinary next boot. `echo disk > /sys/power/state` hibernates a running system (`/sys/power/disk`: `test`, `shutdown`, `reboot`),
  and so does QuokkaOS's `hibernate [-mode …]` (`/sbin/hibernate`). After `shutdown` the board is off; the relay must keep
  the power off 10 s for it to start again (3 s does not always do it), and the boot restores.
  A restored kernel restarts NVMe, the GMAC, the thermal sensor and the display, and sets up the PMIC's I2C bus by one read,
  which the firmware's reboot relies on (S1.6). The GPU is switched off before the snapshot, or with clients put to sleep
  once their jobs end (S1.9), and woken by the next job after the restore. **Only NVMe hibernates, and never while an SD
  card is mounted** (Matt, S1.6): it is not restarted (`may_hibernate_now`). **USB is restarted** (Matt, 2026-12-23: the
  keyboard and mouse are USB): `xhci_restart` brings the controller up from nothing and resets its ports, `hiddev_restart`
  finds the keyboards and mice again for the `/dev/hid` and the thread that are still there
  (`refs/minikern/2026-12-23-hibernate-with-usb.txt`). The old rings, contexts and pipe buffers are not given back: a
  bounded loss of pages for each hibernation. The restart busy-waits about 2 s with the kernel lock held, so a restore
  prints `KLOCK STUCK` and overdue-wake lines once; they are that wait, not a hang.
  **The image is compressed** (S2, format v2): each 1 MiB chunk goes through `core/lzblock` (the LZ4 block format, our own
  code; its decompressor reads untrusted input and is fuzzed), stored raw when that saves no page, its CRC over the
  uncompressed pages. On the board, 14.8% of raw size, the write about as long (CPU-bound on one hart), the restore 20%
  faster. `minikern.hibraw` is the control; `hibimg <file>` checks an image of either kind.
- **Labels** (E2.12, `core/proclabels.h`, `kernel/labels.h`): `/proc/<pid>/labels` says `display`, `display-reader`, `listener`,
  `desktop`, read from what the process holds when asked. A process sets or clears its own `desktop` mark by writing to its
  own file; it can't write another's. `vncd` is `display-reader` + `listener`.
- **The display card, `/dev/dri/card1`** (E2.7, `kernel/kmsdev.h`, `core/kms.h`): there whenever HDMI is configured, like
  `/dev/fb0` (0660, `video`). It has one primary plane, one CRTC, one TMDS encoder and an HDMI connector, and the console
  picture is a framebuffer object shown while the display is lit. Objects, properties and refusals answer as Linux's vkms
  does: `tests/userland/kms` is one binary for both, `compare.sh` judges, and the reference is
  `refs/minikern/2026-12-21-kms-vkms.txt` (vkms with `enable_cursor=0 enable_writeback=0`). What every DRM node has
  (the request envelope, version, client ids, registration) is `kernel/drmcore.h`; the GPU's `drmdev.c` keeps its own
  clients and the render-node rule. Holding card1 open for writing makes a process `display`.
  **Dumb buffers and framebuffers** (E2.8, `kernel/kmsbuf.h`, `core/kmsfb.h`): a dumb buffer is a GPU buffer object of
  contiguous, uncached memory below 4 GiB, so PRIME shares it with renderD128 and the GPU draws into it
  (`tests/gpu/display/dumb_gpu`, on both kernels). Framebuffers hold their buffer; ADDFB refuses memory the display
  cannot read. Every refusal is Linux's, in Linux's order (kms_test's dumb section against vkms).
  **Commits, events, master** (E2.9, `kernel/kmscommit.h`, `core/kmsatomic.h`): the first open is master; atomic commits
  (test-only, non-blocking, page-flip events, modesets), the older PAGE_FLIP and SETCRTC, mode blobs, out fences as sync
  files (`kernel/syncfile.h`). The controller takes a picture at a vsync; the `kms_flip` thread sees it taken and sends
  the event, signals the fence, lets the old picture go. The card runs one mode (a commit may not change it), the plane
  neither scales nor moves. When the last client closes (a killed program included) the console is shown again.
  `/proc/display` says what is shown. 173 lines of kms_test agree with vkms.
  **Mesa on the display** (E2.2, `tests/gpu/display/turning`): `VK_KHR_display` finds card1, its swapchain images are
  card1's dumb buffers, and each present is an atomic flip of one of them (no copy). A mode the card does not run is
  refused at swapchain creation, as Vulkan's CTS expects (the card runs one mode). `/proc/kms` times the flip chain
  (vsyncs a flip waited, the watcher's lateness, event read and commit gaps, where in the frame commits come);
  `/proc/display`'s `flips_taken`/`flips_late` are the controller's own answer. Every flip is taken at the next vsync,
  and 60 pictures a second need the watcher to see it within the frame — which it does once nothing holds the kernel
  lock for milliseconds (pitfalls, "A timed sleep").
  Instruments for this kind of question: `/proc/drmcalls` (each DRM request's count, average, worst), `/proc/syscalls`
  (each call's count, total, worst, sleeps included), `/proc/sleeps` (a timed sleep's lateness: the tick's part and the
  run queue's), `/proc/klocksites` with `minikern.klocksites` (lock holds by site and system call, longest included;
  `nm` names the caller; `echo 0 >` starts it again), `/proc/slowopens` (paths that took over 0.5 ms to open).
- **The virtual output** (Matt, 2026-12-26; `drivers/display_jh7110.h`, `kernel/virtualvsync.h`): the board needs no
  monitor, at boot or after the cable is pulled. "Frozen" is a state of the hardware only (controller stopped, pixel
  clocks gated, transmitter down). With no monitor the display card stays connected and lit in its mode, a picture
  shown through it is remembered instead of written to the controller (and shown to a monitor that comes later), the
  `virtual_vsync` kernel thread makes the vsyncs at the mode's rate (303 in 5 s; a card client flips at 60.5 a second,
  every flip taken), and **nobody is paused**: displayd draws on into `/dev/fb0` and vncd shows it. `/proc/display`
  says `output: virtual`, `hdmi` or `none`, and `virtual_vsyncs`. `minikern.nomonitor` reads the hot-plug line as low
  (a boot with nothing plugged in, proved with it); **`minikern.unplugdark` is the way it was**: the card unlit and the
  programs on the display paused (the next entry, which now needs that option, as `tests/userland/displaypause` does).
  The timer's vsyncs are as late as a kernel thread's wake is (a few counted lost in a boot); the mode with no
  monitor is `minikern.hdmi`'s, or 1920x1080 without. `refs/minikern/2026-12-26-virtual-output.txt`.
- **Pausing on unplug** (E2.13, `kernel/displaypause.h`; only with `minikern.unplugdark` since 2026-12-26): when the monitor goes, processes labelled `display` or `desktop` are
  paused with `sched_freeze_process`, the freezer with a reason of its own: hibernation's thaw leaves them paused. On plug
  they are resumed and sent SIGWINCH. Root can write `unplug` or `plug` to `/proc/display` to run the same path without the
  cable; `/proc/displaypause` shows the state. `tests/userland/displaypause` (run with `hibernate` to hibernate while away).
- **A fixed limit shows as "out of memory" in somebody else's program** (2026-12-20). Khronos' tests failed at 4096 GPU buffers and at
  512 mappings a process, with 8 GB free. Linux's limits are 65530 mappings and none for buffers; ours are 65530 and 32768. A process's
  regions (`struct vma_set`) may live outside the process record: copy them with `vma_copy`, hand them over with `vma_move`, never `=`.
- **A signal ends a sleep early, and `sched_wait_on` then says KERR_TIMEDOUT** like at the deadline (Go's runtime signals its
  threads all the time): who waits for a device looks at the clock and waits again. And **a thread killed in its sleep
  never comes back** unless it said `sched_hold(1)`: hold around whatever must not stay half done.
- **Memory for a device**: `kernel/dmamem.h` (`dma_alloc`), an area with the kernel's view of it. `snoops` says whether the
  device looks in the caches; get it wrong and nothing arrives (`docs/kernel/areas.md` §2.3).
- Detectors kept in tree: `sched_stack_overflows`, `sched_slot_aliases`, `sched_spawn_failures`,
  `smp_hart_misses`, `uspace_replaced_pages`, `uspace_impossible_frames`, `uspace_stale_records`,
  the overdue-wake report, `sched_lost_deadlines`, `sched_missed_pokes`, `uspace_accessed_faults`,
  `mmu_identity_conversions` (a physical address used as a pointer), `trap_report_hart`,
  `KLOCK STUCK` (a hart that waited 2 s for the kernel lock prints the holder's hart, `klock_tag`, where it
  took the lock and the beat hook it runs — raw SBI console, one hart at a time, three per boot),
  `RWLOCK STUCK` (a sleeping lock take that waited ~5 s: the lock's state and who asks), `mem: REFUSED a
  free` (`mem_refused_frees`: a free reaching firmware, image or arena frames, with the caller),
  `uspace: ZERO-AHEAD RECORD CORRUPT` (a zeroing step outside RAM or on kept frames). `minikern.cpuwhy` also
  prints free frames, heap traffic and the address-space counters every 10 s — the leak instrument.

---

## 5. Pitfalls already met

**Boot, privilege, traps**
- **An M-mode CSR read from S-mode is an illegal instruction** — `csrr misa` killed the first spike silently.
- **The boot hart is not hart 0; hart 0 is not even an application core** — take the hart set from the tree.
- **Device-tree cells and physical addresses are 64-bit** — the ARM reader refused the 8 GiB memory node.
- **Link at the address you run at** — linked low, run high, a child's exit woke the parent's low alias
  while it slept on the high one (linker-absolute vs PC-relative addresses), so every `wait4` ran 1 s.
- **A page table must be off every hart before it is torn down** — idle harts run the beat/IRQs on their
  `satp`; they now release to the kernel table and `uspace_destroy` calls `sched_forget_address_space`.
- **A process's table has no identity map (step C)** — a physical address is a pointer only through
  `mmu_phys_to_virt`; a user VA (`copy_in`/`copy_out`) is never converted.
- **Undo kernel-table sharing at every level it was done** — teardown freed copied level-1 tables, and the
  machine died silently when a kernel stack landed on them.
- **A trap's origin comes from the saved `sstatus`** — testing the interrupted `sp` is always true; `tp`
  was reloaded from garbage, all per-hart arrays indexed 0, failing only when boot hart ≠ 0.
- **Set `sscratch` (the "came from user" marker) with interrupts off** — a trap in `uspace_enter_frame`'s
  window overwrote the frame being loaded and entered user mode with a kernel pc.
- **Declare dedicated registers** — `tp` holds the hart id; `-ffixed-x4` guards it though clang skips x4 today.
- **Install ports early; composition-root order is design** — a late kernel lock drifted the ticket counters;
  clocks enabled after storage made SD "could not be clocked".
- **Nothing large goes on a kernel stack** (`-Wframe-larger-than=1024`) — `noinline` on XFS helpers is load-bearing.

- **A port installed by one subsystem is a dependency of every user of it** (2026-12-21, E2.9) — the fences' memory
  ports were set only by the GPU's DRM code, so a display commit's out fence, on a boot without `minikern.pvr`,
  called through a null pointer. The fault was then headed "fault in user code", because the pc (0) is in user
  space's range: the origin is now also taken from `sstatus.SPP`.

- **A TLB fence for every hart is a fence for harts that hold none of the table's translations** (2026-12-21, E2.2) —
  each removal was fenced on all four harts through the firmware, which waits for each: Mesa maps and unmaps buffers
  every frame, and that was 43 firmware interrupts a frame, on harts idle or running others. A hart that has not
  loaded the table holds nothing of it (a load is `csrw satp` + `sfence.vma`, recorded under the lock), so the fence
  goes to `sched_harts_with_space`. 1,872 stress runs (raise-race, memory_test, libc-test's thread tests) clean.
- **A timed sleep wakes as late as the longest hold of the kernel lock** (2026-12-21, E2.2) — the tick that ends a
  sleep runs its scan under the lock. The display card's flip watcher saw ~8% of flips a vsync late, though the
  controller took every one on time, and the program lost those frames (55 a second at 60 Hz). A lockless interrupt's
  work that needs the lock waits the same way (tried, measured, removed). What fixed it was shorter holds, not a
  cleverer waker: 60.0 once the next item was found.
- **A `/proc` file costs what its generator does, under the lock, each time a daemon reads it** (2026-12-21, E2.2) —
  `/proc/ps/by-pid/N/memory_bytes` looked up every page of every region from the root; a Go program's regions are mostly
  reserved and untouched, so one read held the lock 26 ms, and statsd reads it for every process every few seconds:
  10% of all time at idle, and the source of nearly every long hold. It walks the table's leaves now. `/proc/klocksites`
  and `/proc/slowopens` named it in two runs.

- **A long loop under the kernel lock lets the others in — where its state is whole and nobody else can change it**
  (2026-12-21, K4.1). `klock_let_others_in()` gives every waiting hart the lock once and takes it back as the same call.
  It is used between the pages of an exec's load and of its reads and frees, and between the frames an exiting
  process gives back. It is **not** used where a caller relies on one hold: `wait4`'s reaping (a second reaper could
  destroy the same zombie), or anything through a shared holder. The holds over 5 ms are found with
  `minikern.klocksites`: `/proc/klocksites` (by site and system call) and `/proc/klocklong` (each long hold's tags,
  timed). A routine line on a path that holds the lock goes to `klog_kept` (the log, not the console: 87 us a
  character at 115200 baud).
- **Work that never waits never lets the lock go: the block cache's port does it for the filesystem** (2026-12-25,
  plan K4.2, `refs/minikern/2026-12-25-lock-holds-under-a-browser.txt`). With an 8,192-block cache a filesystem
  operation finds everything in memory, and held the kernel lock for as long as it computed: an `fsync` 1.9 s, the
  flusher 2.9 s, an `open` 70 ms, with the pointer and the keys behind it. `klock_let_others_in_when_long()` (after
  0.5 ms of one hold) is called in `irqwait`'s `port_take`, which every block access passes and where every caller is
  already ready for the lock to go (a block not in memory waits there). **Put it where a wait already may happen, not
  where one is merely convenient.** The end of a large process freed its tables in one hold (29 ms): they go a table at a time now, the root taken away first so that a walk let in meanwhile finds an empty space (`pgtable_destroy_stepwise`; 6.5 ms is left, the wait for the other harts to let the table go). A fork gave the child each page with a lookup, an unmap and two maps (five walks of the tables a page): 8 ms a fork of Firefox's fork server, 65 ms once at its start. Both tables are walked in one pass now (`pgtable_give_leaves`: a leaf table of the parent's beside the child's, entry by entry), and a private region's pages are left to that pass; shared and huge regions are still given by their region. 5 ms and under, 15 ms the once. `minikern.forkbyleaf` is the way it was. The hold cannot simply let others in: the parent's other threads may not change the space meanwhile. An unmap tells the other harts once for 32 frames (`give_back_later`), not once a page.
- **Nothing that grows with the number of processes belongs in the timer interrupt** (2026-12-25). `/dev/system_info`'s
  picture walked every process's page tables there: 9.4 ms a second with a browser running. It is taken by a kernel
  thread into a draft, lets the lock go between processes, and is shown in one short copy (readers give up after 64
  odd reads, so the area itself must not stay odd for long). `/proc/beats` gives each housekeeping hook's runs, total
  and worst time: look there before adding one.
- **A display server's frame opens no file, and moves the cursor first** (2026-12-26). displayd ran ahead of
  every program and its frames were still up to 261 ms long under a browser: once a second it looked at three
  files and four `/proc` files inside the frame, and each of those waits for the filesystem or the kernel lock.
  A thread of the ordinary class does the looking now and the frame takes its last result; the cursor (a plane,
  a register write) is placed right after the input is read, before the panel and the composing. `kill -USR1`
  makes displayd log its frames' figures and start counting again, with the longest each part took
  (`refs/minikern/2026-12-26-responsive-under-a-film.txt`). **Priority protects a thread from other threads,
  not from what it asks the kernel for**, nor from a lock an ordinary thread holds: the first hand-over was a
  mutex, and the frame waited 41 ms for the looking thread to get a processor back. It is a counted copy now.
- **A table that is borrowed is not freed** (2026-12-26). A `vfork` child runs on its parent's tables until it execs
  or exits, and only the thread that forked waits for it: another thread's `exit_group`, a fatal signal or an
  `execve` freed them under the child (`KLOCK STUCK` with a load fault in `pgtable_lookup`; the board gone when a Go
  shell was killed while it started a command). Whoever would free tables waits for their borrowers first
  (`no_borrower_is_left`: found by the table's root, 2 s at most, then the tables are kept and lost), and a
  borrower's faults are judged by the owner's regions (`regions_of`): it has none of its own, and an untouched page
  of its parent's was a SIGSEGV. `tests/userland/vforkexit` hangs the board on a kernel without it.
- **`execve` copies only what the file cannot be shared for** (2026-12-26). A segment that may not be written is the
  file cache's frames (`shares_the_files_page`, as K5.2's mappings; `/proc/filecache` `exec_pages_shared`), and a
  segment's memory past its file part is left to the first touch (`minikern.eagerbss` is the way it was): a Go
  program's 32 MiB of `.bss` was 8,282 pages zeroed at every start, 69 ms with the lock, 17 ms now. **A page two
  segments meet on that came from the cache is copied before the second writes into it** (`own_copy_of`).
- **A sound server's place is the real-time class, not a change to the fair floor** (2026-12-26). soundd, a
  daemon with ten seconds on its clock, got no turn while newly started busy programs ran (the fair floor is the
  least clock among the runnable threads of the moment and falls back when something young runs): a tone under six
  busy loops played nothing and YouTube's clock stood. Making the floor only move forward cured that **and stopped
  YouTube from ever starting in Firefox** (the page's second track never arrived; kernel with only that change 0
  of 2 starts, the kernel before it plays: bisected the same day), so it was taken out again. soundd's mixing thread
  is round-robin 30 instead, and the tone plays in real time under the same load. **A long-running fair-class
  daemon is still behind young programs**: that unfairness is open, and whatever fixes it is tested with a
  browser as well as with a tone. KDL's `threads` shows `vruntime_ms`: one far above the rest is this.
- **A new thread is not a thread that woke** (2026-12-26, `fair_start_vruntime`). It starts at its creator's
  virtual clock, at least a slice behind the head of the queue. With a waker's credit, a loop that starts programs
  kept the head of the queue for its newborns: a terminal's key took 0.2 s to show and an ordinary thread woke
  14 ms late; placed at the head itself, they still starved every steadily running thread.
  `refs/minikern/2026-12-26-responsive-under-a-film.txt` has the loads and the figures.
- **A hook called in the middle of a loop over a table may only take note** (2026-12-27). `vma_remove` called the
  "let the file go" hook for each region as it removed it, and letting a file's last reference go releases the object,
  which may sleep (a shared file written out, a GPU buffer given back). Another thread then mapped or unmapped, the
  regions moved in their array, and the removal went on at its old index: **the record of an unrelated, live mapping
  vanished**. Its pages went on working until the next `mmap` was put over it, the addresses looking free. Firefox
  drawing on the GPU died one start in three (a thread's stack placed over the main thread's buffer of script text, a
  load fault in `js::unicode::CountUTF16CodeUnits`, or a `memcpy` running off a mapping's end), and anything that
  unmaps a shared file while another thread maps could lose memory the same way. The hook counts what is owed on the
  file itself (`files_going`, `note_the_file`) and the caller gives it back when the set is whole and the pages are
  gone (`let_the_files_go`). `tests/userland/mapguard` fails on the kernel before (buffers lose their bytes within
  200 unmappings of a shared file) and passes five times of five after; Firefox started ten times of ten.
- **`/proc/misaligned`: loads and stores the firmware did because they were not aligned** (2026-12-27,
  `arch/riscv/sbifw.h`). The U74 does not do an unaligned access: it traps to OpenSBI, which does it a byte at
  a time, about 0.6 us where an aligned one takes a cycle, and the kernel sees nothing of it. OpenSBI counts
  them for each hart (the SBI PMU extension's firmware events 0 and 1; this board's is OpenSBI 1.6, SBI 2.0),
  and each hart reads its counters at its timer interrupts. `grep ^loads /proc/misaligned` before and after
  a program is the measure: Firefox's baseline interpreter made 2.9 million in a loop of 300,000 and ran
  nine times slower than the plain interpreter for it (`docs/ui/firefox-port.md`). **A hart lets go of
  whatever counters it had before it asks**: the boot hart asks once before it knows its place among the
  harts, and with two counters of a kind the firmware counted in the first while the second was read. A
  hart that takes no timer interrupt shows an old figure until it does. The firmware cannot hand these
  traps to the kernel (that is SBI 3.0's), so which instruction made them is found by sampling the thread
  (`thread <tid>` in KDL: the samples pile up on the trapping instruction).
- **`/proc/spacecalls`** (2026-12-27): the same log counted by process, call and length, the commonest first
  (`times pid call bytes`, with `of-a-file` for a mapping of a descriptor). A program that maps and unmaps the same
  lengths every frame shows as its largest counts: gears showed 7 pairs of 36,864 bytes and 5 of 8,192 a frame,
  which were musl's allocator giving emptied groups back, which were Mesa's shader compiler run every frame
  (`docs/gpu/mesa-on-rio.md`, patch 0010). The kernel's own part of that was small (7 us a `mmap` under the
  lock); what such a count is good for is the question it raises about the program.
- **The address-space calls of a dying program** (2026-12-27, `core/spacelog.h`): the kernel keeps the last 4,096
  `mmap`, `munmap`, `mremap`, `mprotect`, `madvise` and `brk` calls with their answers, and a fatal fault's report
  prints those of the process that came within 2 MiB of the faulting address ("before it:"), its last six whatever
  they named ("lately:"), the region records next to the address and whether the set is in order, with the caller
  (`ra`) and the mapping the address is in or past. It is what named the fault above in four boots: the record
  showed a thread's `mmap` answered with a range that held another thread's live mapping, and no call that had
  taken that mapping away.
- **A register of a device whose power is off is never read, and an instrument is code on that path too**
  (2026-12-27). `/proc/gpujobs` measures the core's clock from the GPU's own timer, read "when a job ends, while the
  GPU is certainly awake". A job also ends when a restart gives up what was in flight, and the restart has switched
  the GPU's power off by then: the read was never answered and the bus stopped for every hart, the console and
  the debugger with it (the last line was "pvr: starting the GPU anew"). A restart with nothing in flight had no
  job to end, so every test of restarting passed. The timer is read only when the GPU is up, awake and not busy
  (`read_the_gpus_timer`). Proof: with gears and the desktop drawing, `echo reset > /dev/rio-gpu` three times and
  `echo hang` once: the board went down at the first on the kernel before, and now loses the jobs in flight
  ("job N of context M is lost"), starts the GPU anew and both programs draw on. **Test a recovery path while
  the thing it recovers is busy.**
- **A flush does not read a whole file to find its dirty pages** (2026-12-26): `dirty_from` in the page cache.
- **A part of a named area as a GPU buffer** (2026-12-26, plan E2.3; `core/area.h` `area_part`, `kernel/namedarea.h`).
  `NAMEDAREA_IOC_GPU_PART` on a named area's descriptor gives whole pages of it as a dma-buf (a `pvr_bo` over a
  part: the same frames, the part holds the area), which GL or Vulkan imports and draws into; the range is flushed
  first, and **the program no longer writes it with the CPU** (a dirty line would land over what the GPU drew).
  `NAMEDAREA_IOC_FRESH` drops a range from the caches so the next reader reads what the GPU drew: displayd, before
  it composes. The port (`namedarea_set_gpu_export`) is set with the GPU's nodes; ENOTTY without.
  `tests/gpu/gl/eglscanout <frames> <w> <h> <pages> <area>` draws into a part and reads it back through the
  area: 8.6 ms a frame at 1280x640, 1.1 ms to make fresh, 5 ms to copy out.
- **The table of TCP connections holds 256** (2026-12-26; it was 64). `/proc/net/stack` says `tcp_most_in_use` and
  `tcp_table_full`: a browser's page was seen to hold 27 at once, so 64 was not what stalled YouTube, but one
  more window would have met it.
- **`/proc/gpujobs`** (2026-12-26, `pvr_sched_times`): for each kind of GPU job how many ended and how long they
  were with the firmware, and for fragment jobs how long after their geometry ended; `echo 0 >` starts anew. A
  full-screen quad at 720p: geometry 0.3 ms, the fragment job 7 ms (nine opaque layers: 0.6 ms and 62 ms). Mesa
  hands in two fragment jobs a frame: the picture's, and the stand-by command for a partial render that goes with
  every geometry job and ends with it unpainted (its time is the geometry's: take it off when reading the figures). Its last line is the core's clock as the GPU's own timer counts it
  (409,600 kHz measured: the clock tree is right). The questions about this GPU's speed start here
  (`userland/ui/accel/README.md`).
- **The GPU's core runs at 614.4 MHz** (Matt's decision, 2026-12-26): PLL2 (1228.8 MHz) divided by 2
  (`pvr_power.c`, `pvr_power_core_divider`); it was divided by 3, 409.6 MHz, as mainline Linux has it, and
  `minikern.pvrclk=3` is that again. StarFive's own platform code names 594 MHz on a PLL2 of 1188. No voltage is
  touched. The firmware is told the clock (`core_clock_speed`), `/proc/gpujobs` measures 614,400 kHz from the GPU's
  own timer, the ladder's checksums are the oracle's, pictures are the same to the byte as at 409.6, 52 C after
  a minute of drawing. **The Linux oracle still runs at 409.6**: a timing compared with it is compared at
  `minikern.pvrclk=3`.
- **KDL's `threads` shows each thread's class and virtual clock** (`rt=`, `vruntime_ms=`, 2026-12-26): who the
  fair class will run next, when something seems starved.
- **The report of a dying program names the thread and the mapping at the fault** (2026-12-26): "in thread 396
  "firefox:zfq0"", and "the address is in the mapping ... (prot 0 ...)": a store into a stack's guard, by a thread
  whose stack was too small for a 383 KiB frame of the GPU's driver.
- **A full table took a device with it, and said so where nobody read** (2026-12-26). `/proc` held 72 files; the
  instruments of a few days filled it, the display card's first file was the one refused, and `/dev/dri/card1`
  was not installed (one line in the boot log). 160 now; `procfs_refused()` counts, and the boot prints it
  before init runs. **After adding a `/proc` file, look for that line**, and `ls /dev/dri` shows three nodes.
- **The desktop's threads are real-time** (2026-12-25): the `usbhid` kernel thread at 40, displayd round-robin at 20
  with `SCHED_RESET_ON_FORK` (0x40000000 with the policy in `sched_setscheduler`; without it a thread's class is its
  children's too, as on Linux, and everything displayd launched would run ahead of everything). musl's
  `sched_setscheduler` answers ENOSYS without asking: call it with `syscall()`. `tests/userland/lateness` measures
  what such a thread feels under a load (`lateness 40` and `lateness 40 20`).
- **`riscv_hwprobe` says what the board has** (2026-12-25): the base, F, D, C, Zba and Zbb (the U74, as
  `/proc/cpuinfo`'s string), the machine's three ids from the firmware, and misaligned accesses as emulated. It
  answered zero for every key, on the thought that a runtime's baseline path is the safe one; a baseline path is
  also the one nobody runs any more. (It was suspected of Firefox's JIT fault and cleared: that one is Firefox's own,
  shown by running the same binary on Linux on the board. **When a large program misbehaves only here, run it on the
  Linux oracle before reading the kernel for a day**: `tools/linux/boot_board.sh linux`, RIO's root mounted
  `-o ro,norecovery`, a chroot of it with tmpfs on `/tmp` and `/root`. It took twenty minutes.) `tests/userland/misc`.
- **A wait after a short write is a wake already missed, on loopback** (2026-12-26). A blocking `send` that could
  queue only part of its bytes went to sleep for room, always. Over a wire the acknowledgement that makes the room
  comes later and wakes it; on 127.0.0.1 it comes inside `tcp_send` (K10 above), so the wake was over before the
  sleep began and the sender slept for ever with an empty queue: a 549 KiB reply from a local server stopped at
  8,294 bytes, for any client. `tcp_sock_send` waits only when `tcp_send` took nothing. `tests/userland/loopback`
  (600 KiB in one write, a fast reader and a slow one). Found with a test page for Firefox served from the board.
- **A segment no larger than the peer said it takes** (2026-12-25). TCP read the MSS option of the peer's SYN and
  sent 1460-byte segments all the same. A server behind a tunnel says less (Wikimedia's load balancers: 1,436) and
  drops what is larger without a word: the ClientHello of a TLS handshake, 1,527 bytes with today's key shares, sat
  unacknowledged and every connection to such a host timed out, while hosts that say 1460 worked. `tcp_conn.peer_mss`
  keeps it (536 for a peer that says nothing, never under 64), `tcp_mss()` is the lesser of it and ours. `/proc/net/tcp`
  shows such a connection ESTABLISHED with a `tx_queue` that never drains. `tcp_test` has a middlebox that clamps.
- **Under `-fno-builtin` a loop over bytes stays a loop over bytes** (2026-12-25, plan K5.7). The kernel's `memcpy` and
  `memset` (`lib/kmem.c`), `uspace_copy_in`/`_out` (every `read`, `write`, `send`, `recv`) and the block cache's, page
  cache's and XFS's own copy and zero helpers were all one byte a store. They move aligned words now, and core code
  calls `memcpy`/`memmove`/`memset` through `core/bytes.h` (the kernel's on the board, libc's in a host test). **Whole
  aligned words only**: the U74 has no unaligned access of its own, the firmware emulates it hundreds of times slower.
  `kmem_test` compares the kernel's three with libc's at every alignment and overlap.
- **The filesystem's write path, where the time was** (2026-12-25, plan K5.7,
  `refs/minikern/2026-12-25-write-path.txt`). Found with step tags in `/proc/klockphases` (`KLOCK_TAG_FILE_STEP`,
  `KLOCK_TAG_XFS_STEP`, `xfs_step`): which part of an `fsync` holds the lock. **A tag now survives a sleep and a
  lock hand-over** (`yield_to_scheduler`, `klock_let_others_in`); before, whatever a call did after a device wait was
  counted as "a thread being resumed", and a kernel thread's work still goes to whatever tag its hart last had.
  - *A file grew a block a request*: both free-space trees searched and changed for every page appended. A write's
    new blocks are asked for in runs of up to 64 (`add_a_run`), one block only when no group has the run.
  - *Every write walked all of the file's extents* from block 0 to learn where its allocation ends
    (`allocated_bytes`): it starts at the file's last block, and a write inside the file does not ask at all.
  - *A block's checksum was recomputed after every change to it*, eight times in one allocation. Inside an operation
    `xfs_reseal` of a whole cached block only notes it (`bcache_owe`, `bbuf.owed`); `commit` seals each block once
    before it is logged (`seal_what_is_owed`), and a block dirtied outside any operation is sealed at once.
  - *A flush looked at every slot of the cache for every run of dirty blocks*: fine at 64 slots, millions of visits
    at 8,192. The cache keeps a list of its dirty slots (`set_dirty`, `dirty_head`) and a flush takes the lowest
    block numbers a batch at a time (`lowest_dirty_batch`). **Nothing may hold a place in that list across a device
    call**: `bcache_dirty` takes no cache lock.
  - *A block overwritten whole was read from the device first* (`write_chunk`): claimed without the read.
  Left: making a file is about 1 ms on the board; what remains is checksums over whole logged blocks (the log takes
  every changed block whole, Linux logs the changed parts) and over the directory's scratch block, sealed at each
  step and again when stored.
- **Plenty free is not a run free** (2026-12-25). The file cache keeps a mapped file as one run of frames, and
  the page cache's clean pages are single frames all over memory: after three hours of a browser a 235 MiB
  library could not be mapped (`mmap` ENOMEM, the loader's "Out of memory") with 5.7 GiB free, so a program
  updated on a running system would not start until a reboot. `mem_alloc_user_run` gives the caches' clean
  pages up and asks again when enough is free and no run is found; `/proc/filecache` counts it
  (`runs_made_room_for`). `tests/userland/bigrun` makes the state in a few minutes (two files written a page
  in turn, one removed) and fails on the kernel before. **It makes room, it does not end the need for a run**:
  programs' own pages cannot be given up, and a file kept as pages of its own would need none.
- **A file with no run to lie in lies in an area** (2026-12-26). Making room among the caches was not enough:
  after hours of programs coming and going, 6.5 GiB were free, the caches empty, and no run of 239 MiB. Such a
  file's frames are an area's, anywhere (`spread_frames` in `kernel/filecache.c`), read by the kernel through
  its window for areas (now its whole gigabyte), and the frame behind a byte is asked of the cache
  (`filecache_frame`), **never taken by `mmu_virt_to_phys`**. `/proc/filecache` counts `files_spread`;
  `bigrun <dir> own` makes the state with the program's own memory (every other 256 KiB given back) and fails
  on the kernel before. At most eight such files at once; a ninth is refused as before.
- **Where a spinning thread is** (2026-12-26): KDL's `thread <tid>` now says which region of its process the
  program counter and the return address lie in and how far into the region's file (`region of=pc … in_file=`),
  since `/proc/<pid>/maps` stops at 4 KiB. With the library's symbols that names the function; it is how a
  browser's hang was found to be its own assembler walking a chain that had become a cycle.
- **A cached block is checksummed once** (2026-12-25, plan K5.6): `xfs_crc_ok` asks `bcache_was_checked` and notes a
  pass with `bcache_note_checked`; the note is the slot's and goes when the block is read from the device again or
  claimed zeroed. Only this filesystem writes the cache, so damage that arrives from the device is still seen at the
  first use; damage in memory no longer is (nor is it on Linux).

**Silent no-ops**
- **A textual edit or regex that matches nothing — or too much — is silent** — `ticks++` vs `timer.ticks++`
  left preemption uninstalled; stripping a `kprintf` deleted the call inside it — instrument beside, never around.
- **An option in a notation the parser does not read was not given** — `minikern.isolate=0x8` read as 0; hex parsed now.
- **A lookup that cannot fail fails silently** — `smp_hart_index` returned 0, sharing hart 0's state; now counted.
- **A clamp with no comment is a defect** — `nanosleep` capped at 1 s and reported success.
- **A registration whose result is ignored is a silent no-op** — the housekeeping beat had 4 slots and a
  board boot registers up to 8, all `(void)`: the console poll or HDMI refresh vanished by registration order.

**Syscalls, ABI, signals**
- **Check struct layouts against this architecture's runtime** — `epoll_event` is packed only on x86-64;
  LP64 `msghdr` is 56 bytes with every field moved; user pointers are 64-bit, not `uint32_t`.
- **An argument read from the wrong slot can report success** — `futex` wake count is arg 3; read wrong it woke none.
- **The kernel must not dereference a user pointer** — a bad one faults in the kernel, which is a panic.
- **A bounds check against a constant is not a permission check** — `p >= USER_TOP` let `write`/`clock_gettime`
  touch kernel memory; only `uspace_can_read/write` (page tables, `PTE_U`) know.
- **A parser of untrusted input must be total** — `elf_parse` dereferenced NULL for any length > 64.
- **Growing what a device maps changes a refusal clients rely on** — `/dev/fb0`'s overlay area placed straight
  after the frame let "map past the end" succeed (`fbtest` 223); it now has its own offset, as Linux fbdev's MMIO.
- **A syscall's contract is correctness; "advice" is not permission to decline** — `MADV_DONTNEED` kept
  pages, Go skipped re-zeroing, fresh `[]bool` arrived `true` (control: `minikern.keepadvice`).
- **Each flag is honoured, vacuous or refused, one at a time** — `MAP_SHARED`/`HUGETLB`/`GROWSDOWN` were lies.
- **A stub written for "one of something" lies when there are two** — `getpid`/`gettid` returned 1, so
  Go's `tgkill(pid, tid, SIGURG)` all went to thread 1.
- **A nested signal frame goes below the current `sp`, not at the alt-stack top** (1 in 12 → 0 in 96);
  **per-thread state kept per-process is a corruption bug** (signal mask, alternate stack).
- **FP registers are thread state; an LR reservation is the hart's; a fault's signal must be forced** — an
  unforced one retried the instruction for ever (four million lines).
- **`exit` ends a thread, `exit_group` the process; a signal's default action belongs with the signal** —
  the wrong exit left three spinners (a "hang"); per-sender defaults made `^Z` kill the job.
- **An aligned end is not an aligned block** — start-stack alignment depended on the env-var count's parity.
- **Freeing a TCP connection is aborting it** — a closed socket must finish the FIN exchange.
- **Loopback delivers inside the sender's call** (K10): `tcp_emit` to 127.0.0.1 runs the peer, and its ACK
  comes back, before `tcp_emit` returns — so a sender's sequence and state move **before** the send (rolled
  back if it fails). Counted after, every loopback ACK was for "unsent" data: 2 s round trips, truncated
  streams, and CLOSING pairs trading segments for ever until the 64-slot table was full.
- **A limit sized for one of something fails a real program** (K14, K12): 32 epoll watches, when Go puts every
  descriptor of a process into one instance — sshd's `accept` got ENOSPC and it exited; 64 TCP slots kept
  2 s of TIME_WAIT each (now recycled when full, as Linux). Size per-process tables by `FD_MAX`.
- **After a FIN, a read that empties the buffer is EOF and no window update is sent** (K11): the update
  reached a reclaimed peer, its RST turned the reader's EOF into "connection reset".
- **`splice` answers EINVAL, not ENOSYS** (K9): Go's `io.Copy` between TCP connections falls back to
  read/write only on EINVAL — with ENOSYS an echo server echoed nothing.
- **Every readiness change must reach the poller's wait, not only its count** — sockets bumped the count but
  never woke `epoll_pwait`, and an ACK that freed send room told nobody: Go servers with a timer pending
  slept to it (1–26 s a request) while timer-less qmcd looked fine. Test a daemon *with* timers.
- **`EPOLLET` is a contract, not a hint** — epoll ignored it, so an always-writable descriptor was
  reported on every call: idle QuokkaOS init spun at 23,000 `epoll_pwait`/s (25–70 % of every hart
  "busy"). Edges come from the file's `poll_gen`; `minikern.cpuwhy` prints where time goes every 10 s.
- **A flag `clone` ignores is a promise broken later** (2026-12-19) — musl exits a thread with its thread-list
  lock held and lets the kernel's `CLONE_CHILD_CLEARTID` clear-and-wake be the unlock; ignored, the next exit and
  the joiner slept for ever, long after the call that "worked". `execve` must forget that address.
- **Ask who may, not only whether it exists** (2026-12-19) — `kill` and `tgkill` had no permission check at all:
  any user could end root's services. One rule now, `core/sigperm.h`, for `kill`, `tkill` and `tgkill`.
- **What `setgroups` stores must be asked** (2026-12-19) — supplementary groups were kept, inherited and read back, and no
  permission check looked at them: a member was refused what the group may do, and let in where the mode keeps the group
  out (0604). `uspace_group_for`. Found by running our own tests on real Linux: **qemu-user as an ordinary user is not the
  reference for what root does**, and the three "quirks" noted from it are indeed only its own.
- **A signal's default may be to do nothing** (2026-12-19, B2.3) — every `SIG_DFL` was fatal, so `SIGCHLD`, `SIGURG` or
  `SIGWINCH` sent to a program that had not asked for it killed it. Defaults and which calls `SA_RESTART` repeats are
  `core/sigrules.h`; a fault's `si_code` was also left behind for the next signal to report.
- **`mprotect` must not touch what a page holds** (2026-12-19, B2.4) — `PROT_NONE` dropped the pages (the bytes came back
  as zeroes), and a page not present was backed with zeroes: over a page out in swap, and in place of a file's contents,
  which is what a loader's RELRO step does. Withheld pages are leaves without `PTE_U` (`PTE_HELD`); absent ones wait for
  their fault. Code written through one hart is fetched by another: `mmu_sync_code_everywhere`.
- **`execve` takes a relative path** (2026-12-19) — it was refused, hidden by shells that pass absolute ones. Its buffer was
  128 bytes and the resolver writes 256: check both ends of a call before joining two that never met.
- **A child's end is a signal, sent when it can be reaped** (2026-12-19) — `SIGCHLD` was never sent (Go waits in `waitid`).
  Sent at `exit` it would come too early: a handler's `waitpid(WNOHANG)` finds nothing while the last thread is still on its
  hart, and is never told again. `uspace_became_reapable`.
- **Real-time signals are counted, others merged** (2026-12-19) — libc-test's `raise-race` sends 100 and waits for 100.
- **A refused `open` must not `release`** (2026-12-19, C0.1) — the watchdog carried a workaround for it. `kernel/chardev.h`
  says what each step of an open may expect; a driver's node is registered there once, with its device number.
- **A default the kernel forced hides what programs leave out** (2026-12-19, B2.6) — `mkdir` gave 0755 whatever was asked;
  honouring the mode made every new directory world-writable, because init had umask 0. It starts at 022, as on Linux.
  `O_EXCL` followed a symbolic link and `O_NOFOLLOW` and `O_DIRECTORY` were ignored, though programs rely on them for safety.
- **A CPU number is not a hart's place** (2026-12-19, B2.7) — place 0 is the S7 on the board, so a thread pinned to "CPU 0"
  waited for a hart that never schedules. `core/cpumap.h` at the system-call boundary. QEMU has no such hart: only the board
  showed it.
- **A call's price was its place in a list** (2026-12-19) — the dispatcher searched six tables in turn; it is an index now.
- **A subsystem installed at the tail of an unrelated one goes with it** — `/proc` was installed only when the
  temperature sensor bound, so the emulator never had one and a failed sensor would have taken it away.
- **A failed call that sets `sepc` itself must still step** — a refused `execve` re-ran with its error as the path.
- **A descriptor's every query must agree with the file** — `O_RDWR` unreadable, `fstat` "empty chardev",
  `stat` ino 0, `fsync` EBADF on writers: each alone was enough to stop SQLite.

**Memory and address space**
- **New code is synced to every hart's instruction cache, not the writer's** (2026-12-19, B2.9) — `execve` did `fence.i`
  here only, so a thread that moved ran what the next hart remembered of those pages from their last program: an illegal
  instruction or a wild store, one run in six of a musl program between others. `mmu_sync_code_everywhere`. **Alternate
  programs in a stress test**: the same one again and again leaves identical leftovers and passes for ever.
- **Never take apart the table you are running on** (2026-12-19, B3) — `execve` freed the old address space while the hart
  was still on it, starting with the kernel's half: it lived on what the TLB remembered, until a dynamic program had more
  to free and the hart faulted for ever in the trap entry, its stack gone, with no output. The new space loads first.
- **Replacing a page is a removal too** (2026-12-19) — the copy a write makes after `fork` was flushed on the writer's hart only,
  so the process's other threads went on reading the old frame, the child's by then and anybody's later. Every threaded
  program that forks with copy-on-write had it (50 rounds of 50 in `memory_test`); it showed as one hang in hundreds of
  `raise-race` runs, as a counter that lost increments. Go's forks share the space and never met it. **A stress that passed
  once is one sample**: the same 30 minutes were clean the run before.
- **`fork` gives each page once** (2026-12-19) — the break was walked again after the pass that gives every leaf, so a
  process with a heap on its break (every musl program that allocates) could not fork: EEXIST. Go never uses the break.
- **What is kept must be kept where it is** (2026-12-19) — the device tree, which the command line and every driver's probe
  read, was "reserved" next to the page-table arena because its address was not at hand. A program that used nearly all
  memory was given its pages, and `minikern.halt` had vanished by the end. `bootinfo.blob`; freeing it is refused too.
- **A search that failed must go on after what stopped it** (2026-12-19) — `alloc_run` went on one frame further and
  counted the same short run again for each of its frames: 94 ms for 4 MiB, lock held. 7 ms now.
- **Uncached memory is for a device that does not look in the caches** (2026-12-19, K2.6) — given to one that does (the DMA
  controller was measured; GMAC and NVMe work without flushes), nothing arrives: its writes stay in L2, and the CPU reads past it. `areas.md` 2.3.
- **An uncached page's table entry holds the alias, not the frame** (2026-12-19, K2.5) — `mem_free_pages`, `mem_share_page`
  and `mem_page_shares` fold it back (`mmu_frame_of`). Anything else that takes a frame from a table must do so too.
- **No broadcast TLB flush here; a stale translation reads the wrong page** — removals reach every hart before
  free, additions only local (broadcasting both made 1.6x into 0.6x).
- **An assumption defended by a workaround is hidden, not measured** — `pgtable_map` set A|D always, so the
  claim "U74 sets A/D" was unfalsifiable until reclaim cleared one bit and the core looped.
- **The address-space record must include everything, and each building path records with its mapping** —
  stack/trampoline unrecorded; `mmap` placed over the live stack; `uspace_stale_records` now reports.
- **Forgetting a range is the unmapping** — `munmap` left the record, and demand paging made it a working UAF.
- **A range check must check the whole range** — hinted `mmap` tested only its first page and zeroed a live heap.
- **A page and a mapping differ in size** — 2 MiB: freeing the lookup address leaked 511 frames; align the gap, not the address.
- **fork copies what is mapped, not what is recorded.**
- **A rights change must not undo copy-on-write** — `mprotect(PROT_WRITE)` re-mapped a page still shared after
  `fork` with the plain write bit, so parent and child wrote one frame. A writable private page whose frame has
  another holder is now made `PTE_COW` (`protected_bits`); `minikern.protectshares` is the control (fbtest 191 vs 255).
- **`MAP_SHARED` maps the device's frames; nothing else may stand in for them** — a shared region is backed by
  `file_ops.map_page` on fault, populate and `fork`; `mprotect` of an absent shared page must not back an
  anonymous zero page there.
- **A non-huge region can hold a 2 MiB leaf (THP)** — anything that works page by page calls `split_huge`
  first; and ask `pgtable_megapage_free` *before* allocating a megapage (allocate-then-refuse zeroed 2 MiB
  per 4 KiB fault, 15× slower).
- **An idempotent step changes its callers' meaning** — "already present" was then filled from the file over live data.
- **A resource is released at its last use, not at the decision** — a slot marked free while its thread still
  stood on its stack (`THREAD_DYING` fixes it).
- **A process that shares another's table owns none of it** — a `vfork` child that exits before exec'ing
  (a failed exec: Go's child exits 253) was still `built` once exit cleared `shares_pt`, so the parent's
  `wait4` destroyed the parent's live tables: the 2026-12-14 board freezes, each after a shell pipeline
  into a command the board lacks. Ownership is a flag that must be given up, not inferred
  (`uspace_destroy` refuses `shares_pt`; `src/userland/vforkfail` is the regression).
- **Freeing the tables is not freeing the memory** — `pgtable_destroy` frees table pages only, and for the
  kernel's whole life nothing gave back the frames a process mapped: every exit leaked all of it (~20 MB a
  short Go command), 8 GiB went in five minutes of SSH sessions and the board froze (2026-12-15).
  `uspace_destroy` now walks every leaf (`free_every_frame`) — the tables, because the regions do not list
  the ELF loader's text and data. Kernel stacks leaked the same way, four pages a thread (`stack_for_slot`).
  A board run that execs a few programs on 8 GiB never shows a leak: watch `cpuwhy: free` under load.
- **A 32-bit index shifted into an address wraps at 4 GiB** — `pmm_alloc` returned `base + (index << 12)`
  with `index` a `uint32_t`: every frame past +4 GiB came back 4 GiB lower — a page someone already held,
  or (a 2 MiB block) OpenSBI's PMP-protected base, where the zero-ahead hart faulted with the kernel lock
  wanted and the board froze. The host test had a high *base* and small indexes, so it never shifted more
  than 20 bits; widen the operand, and test the index, not only the base.

**What a program is given**
- **A loader's defaults are not the caller's environment** — `execve` never copied `envp`: every program
  started with the kernel's `HOME=/ PATH=/`, so an SSH session could not find `/bin/top` by name and a
  variable a parent exported never reached its child, while everything that used absolute paths worked.
  The defaults are now only for what the kernel starts itself (`struct exec_vectors`).
- **A per-item limit is a limit on the whole** — each `execve` argument had its own 128-byte slot, so any
  `sh -c` longer than that (an SSH command line) failed `ENAMETOOLONG` ("file name too long"). One pool
  now, as Linux's single limit; the stack builder recomputes string addresses instead of a 32-entry array.
- **A deadline on a wait that is meant to be long is a failure mode** — blocking reads answered `EAGAIN`
  after 30 s "so a mistake is diagnosable", and Go reads `EAGAIN` on a blocking descriptor as an error:
  every idle login ended after 30 s. A login shell reads for hours on purpose.
- **A path's last link is the one programs meet** — the resolver followed links before the last component
  only, which is right for `lstat`/`unlink`/`readlink` and wrong for `exec`, `open` and `stat`: `/sbin/init`
  worked because boot named its target, and `/bin/nano -> nanog` was exec'd as its link text (ENOEXEC; the
  shell then ran it as a one-word script, so the file argument vanished). `syscall_follow_last_link`.
- **A terminal without a pty is not a terminal** — with only the console's discipline, sshd declined the
  terminal request, the client edited lines itself, TAB arrived as a literal tab and ^C killed the client.
- **A struct the kernel reads from a program is the program's ABI, even when nothing uses it yet** —
  `SO_RCVTIMEO` read the LP64 `struct timeval` as two 32-bit fields, so any timeout under a second was
  "for ever"; and netlink's `getsockname` answered a `sockaddr_in`, so Go's `NetlinkRIB` (and with it
  `net.Interfaces()`) failed every dump. Go's own networking sets neither, which hid both until `ping`
  and `ifconfig` arrived (2026-12-15). The netlink board test was a C program that never asked for
  its name; `internal/adapters/netos`'s tests, cross-built for the board, now ask what Go asks.
- **"Moved nothing" is not "would block" when nothing was asked for** — a pipe answers a write that moved
  no bytes with `EAGAIN` (full), and a zero-length `write` reached it the same way: `head` writing an empty
  slice at the end of its input failed "resource temporarily unavailable". `sys_write` returns 0 for zero
  bytes first, as Linux does (2026-12-15).

**Scheduling and SMP**
- **A thread another thread's exit has ended must never block, and a zombie is reapable only when none of its
  threads remains** (2026-12-16, `docs/STABILITY.md` K1). Every blocking path set `THREAD_BLOCKED` over a
  sibling's `THREAD_DYING`, and `wait4` reaped on `zombie` alone; both let a thread be resumed into freed page
  tables with the kernel lock held (`KLOCK STUCK`, ~1 boot in 25). `told_to_end` + `sched_threads_of`.
- **A thread an exit ends must not be ended while it holds a lock, and must run no new call** (2026-12-16,
  `docs/STABILITY.md` K13, K15). Ended at its next wait, a thread inside an XFS read never ran its release:
  `RWLOCK STUCK … readers 1` on the root and no file operation ever again. Holds are counted per thread
  (`sched_hold`, through the rwlock and device ports); a holder finishes and leaves at its next wait holding
  nothing or on its return to user. And an exit that lets the lock go to wait for its siblings lets a sibling
  that was spinning for it run its call — a `clone` made a thread nothing waited for, resumed into freed
  tables. An ended thread leaves at syscall entry; `clone` refuses a dying process.
- **An exiting thread outlives its own address space** (K18, the load hang): `uspace_exit` frees the tables
  and then closes descriptors, and a close can sleep in XFS. Resumed, the thread was handed its freed tables:
  the next fetch faulted with the lock held (`KLOCK STUCK`, tag stuck at `0x3000_0000 + tid`, before "address
  space loaded"). It runs on the kernel's table now (`is_the_exiting_thread`). **A guard that names the thread
  beats a theory**: two plausible fixes (K15, K17) did not stop the hang; `space_is_alive` + provenance fields
  (`spawned_by`, `exited_by`) named it in one run.
- **An orphan goes to init** (K16): nothing reparented, so a zombie whose parent died held its slot for ever.
- **"Blocking makes the hart idle, and idling releases the lock" holds only if the wait is still pending when
  the loop looks** (K17): the exit's 100 µs sibling wait expired before the scheduling loop got to it, the
  thread was resumed at once with the lock still held, and the sibling it waited for spun for that lock on
  another hart. A wait whose progress depends on another hart taking the lock lets it go explicitly
  (`let_the_lock_go_once`; the ticket lock queues the retake behind the waiters).
- **A table is as fast as what a scan touches** (2026-12-19) — counting who wants to run, on every return to user, read the
  state field of 512 entries over a kilobyte apart: a cache miss each, half of every system call (21 us to 10.5 on the board).
  The states are an array of bytes of their own now (`states`, sched.c).
- **Anything on every return to user is paid ~5,000 times a second by an idle QuokkaOS** (a dozen Go runtimes):
  a full thread-table scan there was 44 % of all kernel-lock time. Measure with `/proc/klock`.
- **A counter user space reads is not cosmetic** — racy `running++` lost increments: Go saw `NumCPU=2` of 4.
- **Marking a thread is not stopping it** — a user spinner needs an interrupt; `sched_yield_now` must not
  overwrite a state other harts set (dying threads came back runnable).
- **A call holds the file it acts on** (2026-12-19) — `read`, `ioctl`, a socket call kept the bare pointer over their sleeps, so a
  thread that closed the descriptor meanwhile freed it under them and the kernel jumped through what was left: any program
  could do it. `fd_use` holds until the call returns (`fd_done`); a thread ended in its sleep leaves its holds to whoever ends
  the process (`file_lost`). `fd_get` is only for a look, and for `poll` and `epoll`: what they watch must be able to close.
  `tests/userland/closing`.
- **`fd_install` takes the file, also when it fails** (2026-12-19) — five callers, four of which put it a second time: memory given
  back twice at the descriptor limit. Test each call with no descriptor left.
- **A poke is not a delivery** — SSIE was off on the boot hart, invisible while pokes hit idle `wfi`; count sent and taken.
- **A kernel thread is a thread without a process** (2026-12-19, C0.3; `sched_start_kernel_thread`) — it runs on the kernel's
  table, always with the kernel lock, and outlives init's start, which wipes the thread table and restarts the ids. Its
  own ids begin at 2^40, so no program can name one. An interrupt whose work must wait uses `kernel/irqthread.h`: the
  source stays masked until the thread is done, as a level-triggered line needs.
- **The deadlock detector cannot see deadline-blocked threads** — the overdue-wake report in `sched.c` says a wake 1 s late on the console.

**Devices**
- **An interrupt with a deadline must not wait for the kernel lock** (2026-12-20, E2.6). Every trap took the one lock
  first, and the PLIC sent each source to the boot hart only: a vsync waited behind holds of up to 44 ms (773,037 of
  858,095 acquisitions contended) and 290 of 3,600 frames went unseen. It took three changes, each measured: a
  handler marked `lockless` runs as soon as the trap claims it (239 lost); such a source is routed to every hart
  (`plic_route_everywhere`, 164 lost); and a hart spinning for the lock serves it from the wait
  (`klock_set_waiting_hook`, on harts whose context holds routed sources only): 0 lost, gaps 16,662 to 16,670 us.
- **A register named "current position" may not report one** — the DC8200's scan location read 0 with the
  controller running; a 1 ms watch called a working scanout dead. Count an event the hardware raises (vsync)
  over a window longer than its period (16.7 ms), and print registers when it does not come.
- **The width and spacing of an MMIO access are its contract** — UART `reg-shift`/`reg-io-width` garbled
  output; GPIO byte stores were discarded (1 pin of 4 worked).
- **The PLIC ignores a completion for a source that is not enabled** — a handler that masked its own
  source before the trap completed the claim left the gateway waiting for ever: one interrupt, then
  silence, which read as a broken PCIe bridge for weeks. Mask after completion (`irq_mask_when_completed`).
- **A console line is milliseconds of lock** — ~87 µs a byte at 115200: a diagnostic `kprintf` left in
  `clone` was the "8.5 ms clone", a program's `write` held the lock 8 ms. Program output is queued now;
  a kernel line on a hot path still costs its length — gate it (`minikern.errors`) or count it.
- **A stale record of "what is broken" is a hypothesis** — "irqwait ignores its deadline" and "no INTx bit
  is set" were both false when measured; rerun the reproducer before building on an old diagnosis.
- **A 64-bit register written as two halves commits on one of them** — the VL805 takes the value when the
  *high* half is written, so high-then-low committed every xHCI ring pointer as 0: commands ran, events
  went elsewhere. Low half first, as xHCI orders it. And **read-modify-write of a status register must not
  carry write-one-to-clear bits back** — PORTSC's `PED` disabled the port the reset had just enabled.
- **Registers that cross a clock domain may sync on one particular write** — the GMAC's address reaches
  the receive side when its *low* word is written; written low-then-high, the filter never saw the high
  half, and a perfect read-back hid it (months of promiscuous mode). Follow the order the databook gives.
- **A clock index belongs to a generator; read the node's `clocks`/`resets`** — aon pinctrl `rc -5`; and
  not every CRG clock has a gate (inverters), so the read-back check answers three ways.
- **Clocks, resets and the register window are part of a driver** — an unmapped window is a `load page fault`.
- **A board has two of everything** — MMC, pinctrl, PCIe, GMAC: probe all, never stop at the first match.
- **A console is not equally trustworthy at every stage** — `minikern.uart=sbi` showed the boot completing all along.
- **SD: a CRC-less response must not be CRC-checked** (`SD_RESP_SHORT_NOCRC`); **CMD55 carries the RCA once
  selected** (an extraction dropped it).
- **A controller's response layout is the controller's** — SDHCI drops the CSD CRC byte; shared math gave 465 blocks.
- **SD multi-block:** `CMD18`+`CMD12` (stop even after error), four commands set `DATA_EXPECTED`, `DATA_OVER` is per transfer.
- **A conservative clock is a cost** — 25 MHz is every card's default; 5.0 → 8.2 MB/s. Measure with `minikern.diskbench`.
- **A hub's transaction translator can mistime the frame's end, silently** (2026-12-23) — the board's VL805 (firmware
  `00013726`, older than `0x0138c0`) took SETUP from full-speed devices behind its USB 2.0 hub (wireless receivers) and
  never returned the data stage, with no error; U-Boot and Linux 7.3.9 fail the same way here. The control doorbell is
  rung only in microframes 1..4 (`vl805_hub_tt_timing`, `refs/minikern/2026-12-23-usb-vl805-tt-timing.txt`).
- **Marking rows dirty is not showing them** (2026-12-23) — `MINIKERN_FBIO_DIRTY` left the rows to the 10 Hz cache
  flush, so a moving window showed in cache-line pieces. The ioctl flushes its rows at once (`fbdev_set_flush_port`).
- **A count kept per search is a count reset per search** (2026-12-22) — `select_bridge` set the window's
  handed-out count to 0 each time a search chose the bridge, so the second device found was given the first one's BAR:
  in QEMU (no BARs from firmware) xHCI's reset went to the NVMe controller and `/init` timed out. Kept per bridge now.
- **PCIe: an emulator answers every bus, a root complex does not** — no completer hangs; sweep only buses bridges
  name, slot 0 behind a bridge; keep firmware BARs.
- **NVMe data pointers must be page-aligned; `kzalloc` is not** — QEMU accepted mid-page pointers.
- **A netboot inherits U-Boot's device setup; a local boot does not** — the YT8531's RGMII delays were
  U-Boot's, so from SD the GMAC received 0 frames. Program it from the tree; compare warm vs cold with
  `minikern.gmacdump`.
- **A wait that drops the kernel lock opens the driver to a second caller** — and everything above it:
  NVMe's `irqwait_wait` let a second command rewrite the one static PRP list the controller was still
  reading, and take the other waiter's completion; the buffer cache's gather buffer and a slot being filled
  were reused the same way (right LBA, another buffer's bytes). Hold an `irqwait_device` from building the
  command to consuming its completion (`nvme_io.c`, `bcache_set_lock`), and test with a second thread let
  in mid-transfer plus an unlocked control (`nvme_io_test`, `bcache_concurrency_test`). XFS above the cache
  and FAT each hold their own lock (ROADMAP §3 L1, below). **A flush that sends nothing is a write-ahead
  order that holds only until the power goes** — `nvme_flush` was a no-op; it sends Flush when Identify says VWC.
- **Everything that touches the network stack holds the kernel lock, the boot path included** — the
  boot hart's netfs loads ran without it while another hart's beat polled the same ring: framing breaks
  and a suspended receive DMA, ~5% of boots. `dwmac: … overlapping polls` counts it.

**XFS**
- **`logstart` is AG-encoded** — read and write disagreed; an empty disk passed by luck (zero = never written).
- **`mkfs` stamps the whole log with cycle 1** — walk records; bisecting needs a partly wrapped log.
- **`ro_compat` constrains writers only; judge `incompat` flags one by one** — refusing `mkfs` defaults made the reader useless.
- **`nrext64` moves fields, per inode, it does not widen them** — the old offset read the attr count: empty files.
- **On v4, v3-core fields (offset ≥ 100) are fork data** — one owner per field (`ftype` was reset later) and
  one `xfs_reseal`, never hand-rolled checksums.
- **Bound a writer by what the inode holds, not a local array** — 256-byte inodes (`mkfs` default) overflowed.
- **`XFS_FORK_MAX` is 412 (v4 core), not 336** — 336 is a v5 512-byte inode's fork; the `-176` constant refused all v4.
- **A b-tree fork is refused, never truncated** — a short `fork_len` moves every pointer.
- **Judge soft quotas on the post-charge count** — a refund never cleared the deadline; assert on counters.
- **`xfs_repair -n` judges every writer change** — `xfs_write_test` (host, real `mkfs.xfs` images: minimal,
  defaults minus rmap, defaults) found 20+ writer bugs the reader never noticed: unaligned inode chunks,
  unstamped v5 `blkno`, stale `bestfree`, unwritten `di_anextents`, wrong rmt-attr header, attr sizes, ftype.
  Add a step to `test/xfs_writecheck.c` for any new write path; run steps alone to bisect (`<image> <step>`).
- **The reverse map is kept, merged by the checker's own rule** — `rmaps_are_mergeable`; a merge repair makes
  that the disk lacks reads as "missing record". rmapbt blocks come from the AGFL (topped up first, mapped
  `OWN_AG`; `fdblocks` = freeblks + flcount + btreeblks); non-root blocks must stay half full.
- **Every writer edit goes through a whole structure, not an in-inode shortcut** — `xfs_btree.c` (any
  AG b-tree; keys are Linux's on-disk layout: alloc keys are the 8-byte record, not the start alone),
  `xfs_fork.c` (load the extent map, edit, store as extents or a bmbt of least height), `xfs_fill.c` (holes,
  unwritten, CoW). Free list first: `xfs_agfl_ensure` before any change to the AG's trees.
- **A leaf split relinks both neighbours; a new leaf goes past the highest offset** — the old split left
  the next leaf's `back` on the old leaf and placed leaves by child count, which collided once emptied
  leaves were given back: the board's 1,200 names lost the last one (host step `boardgrow`).
- **A block new to a file is zeroed, and a truncate zeroes the tail it keeps** — otherwise the disk's old
  bytes (a deleted file's, or a trimmed block's) become readable; the trim step's poisoning drive found both.
- **The free list fills as well as empties** — shrinking trees put blocks back on the AGFL, and a full
  one refused the next free (`NOSPC` truncating 900 extents). `xfs_agfl_ensure` drains it by raw paths
  (`xfs_free_raw`, `xfs_rmap_unmap_raw`) that never ask for the list again.
- **A log is only proven against one Linux wrote** — `scripts/make_linux_log.sh` boots the host kernel under
  QEMU (no root) to make one. The first replay of it found five bugs the self-written logs could not: the
  writer's transactions said client `LOG` (Linux skips those), Linux logs buffers *unsealed* (reseal by
  magic), the logged core's shape depends on `NREXT64`/`BIGTIME`, the dquot version is 1, and quota files
  are size 0 with records packed per block.
- **The log is a ring** — append at the head found at mount, in its cycle, padded to the stripe unit;
  replay from the newest record's tail. `xfs_db -x -c 'logformat -c N'` makes a used log without root.
- **The unmount record comes only after the in-place blocks are on the device** — written after every
  commit, it said "clean" while the cache still held the metadata: a power cut mounted the board's root
  read-write with two unreadable inodes. Now `xfs_flush` (`xfs_log_checkpoint`) writes the log (the
  cache's write-ahead range, also honoured on eviction), then the rest, then the unmount record; records
  since name the first open one as tail. Host step `commitcrash` (with the old order as control).
- **Corruption met at run time is recorded (R1)** — a corrupt inode read on a writable mount sets `NEEDSREPAIR`
  on disk at once and answers `EUCLEAN` (`KERR_UCLEAN`), not `EIO`; the next normal mount refuses the
  filesystem; the boot repairs it (R6, `xfs_boot_mount`, by `minikern.xfs_repair`) on a mount made with
  `repair_mount`. **R1 without R6 in the same image is a board that will not mount its root.**
- **A bad inode's blocks are found by owner, never through its fork** — the fork is the part that cannot be
  believed; `xfs_repair*.c` collects every reverse-map record of the bad owners in one walk and frees through
  the writer's paths (`xfs_free_data` on reflink, so a shared block is only unshared). No reverse map: refuse.
- **A freed inode number is the next one allocated** — repair's `lost+found` took the cleared directory's own
  number, so a moved subdirectory's `..` already "pointed" at it and the re-parenting code ran on nothing. A test
  of a path that depends on numbers must make the numbers differ (`repairtwo` makes `/lost+found` first).
- **A repair is judged by `xfs_repair -n` and then by itself** — every damage step ends with a check-only repair
  that must find nothing, and `repairclean` after all writer steps must find nothing on every image: a verifier
  that flags a sound inode would clear somebody's file.
- **A bad inode's type is read from its blocks, and doubt keeps the data** — its core is garbage, so "is it a
  directory?" is asked of the first written data block the reverse map gives it (a directory block naming it
  as owner); anything else, ambiguity included, is recovered into `/lost+found/<ino>.recovered`, never freed.
  The recovery runs last, so the dead number is not reused while the map still credits it with the data.
- **A create that fails must not have allocated** — `xfs_create`/`xfs_mkdir` of an existing name took and
  wrote an inode before the directory refused the name: a disconnected inode per attempt. The name is looked
  up first now; found by repair naming `<ino>.recovered` twice.
- **A count the mount accepted is not a loop bound** — the mount checks only `dblocks <= agcount * agblocks`, so
  the fuzzer's superblock claiming 4,294,967,295 groups hung the repair's header pass; repair now requires the
  count to match the size and stops at the first faulty group (input pinned in the `FuzzXfs` corpus).
- **A damaged group is rebuilt from what owns its blocks, never from its trees (R5)** — the trees are what failed.
  Owners are every sound inode's forks (any group's inode), the group's headers, log and chunks, and the bad
  inodes' reverse-map records as *evidence*, which never outranks a sound inode. A lost AGF loses only the root:
  the reverse map's blocks name their group and the UUID, so a scan finds them and a node that walks whole is the
  root; the dead database is then recovered from that (`repairagboth`). No map at all: say "unfound", invent nothing.
- **The records that describe the pool must describe the pool** — the first rebuild laid the free list inside the
  `OWN_AG` run but built the inode and reference-count trees as if it were not there: they landed on the free
  list's blocks (`xfs_repair`: "refcount btree block claimed (state 2)"). One layout, one loop that walks it.
- **A full group needs free-list blocks, not a run** — the rebuild first left the AGFL empty, and the writer's refill
  asked for one run of 2 × need: on a full group every later unlink was `NOSPC`. The rebuild fills the list from
  its pool now, and `refill` takes several runs, halving the ask.
- **A check-only pass may only ask trees it can trust** — the plan asked the reference-count tree whether a dead
  file's blocks were shared, through the garbage AGF, and refused. The passes read a damaged group through
  `xfs_rp_inobt_each`/`xfs_rp_rmap_each` (evidence until it is rebuilt), and nothing else may open its trees.
- **Every group damaged is a misreading, not damage** — the wrong device or offset; rebuilding would write a
  filesystem over whatever it holds. Refused, as is a damaged secondary superblock.
- **The judge can crash on the damage** — `xfs_repair -n` (host xfsprogs) segfaults on an AGF of `81 c7 …` bytes, so
  a damaged image is judged only after our repair; the check-only report is the before-picture.
- **A lock per object protects nothing that is shared between objects** — the XFS core's scratch (`fs->dirblock`,
  the extent-map array, the log record, attribute buffers) was module-static, so a lock per volume still let a
  read on one volume take another volume's bytes mid-gather (`xfs_lock_test`, the controls). It is per volume
  now (`struct xfs_scratch`, `xfs_set_scratch`) and so is the lock; a tool that gives no scratch shares the
  module's one and must share one lock. FAT's core still keeps module statics, so FAT has one lock for all.
- **"Read-only" is a claim to check, not a mode to assume** — a reader that meets a corrupt inode writes the
  superblock (R1), and a directory read on `-n size=8192` uses shared scratch: under a shared hold the first is
  deferred to the leave (exclusive, re-checked), the second takes the lock exclusive. Entry points enter once
  (`enter_volume`/`leave_volume`) and never call another public entry inside: the lock is not re-entrant, and a
  callback handed to `xfsmount_list` runs with it held.
- **A lock that its holder must read through needs to know who holds it** — the live repair holds a
  directory exclusive and then looks it up through code that takes it shared; without an owner it waits for
  itself. The rwlock records `who` from the sleep port (`sched_current_tid` via `irqwait_set_identity`), and
  the kernel's port had none until the last step — host tests, with `pthread_self`, could not have shown it.
  A port field a test fills and the kernel does not is the same failure as a port never installed.
- **A test whose control cannot fail says nothing about the mechanism it controls** — the live repair's
  "no half-way listing" passed with the repair-side lock removed (the blocks stayed cached between the two
  removals, so no device wait opened a window). Say so, and prove the mechanism where it can fail (case 4).
- **The cache's lock already serialises one volume; find what it does not cover before blaming it** — held
  across every device call, it keeps a second operation on the same volume out of the first's device wait. The
  interleaving was across volumes (other caches, shared statics); reasoning from "the kernel lock drops" alone
  overstated it (ROADMAP §0).
- **A directory read before an edit describes a directory the edit may have replaced** — `rename` is add then
  remove, and adding a longer name can move the directory out of its inode (shortform to block); the remove
  then searched the old shortform bytes, answered ENOENT and left the file on two names with one link
  (the board's `/bin/sh` → `sh.prev-…`, 2026-12-15, repaired live by `xfscheck -repair`). Each step reads
  its directory again (`add_to_fresh`/`remove_from_fresh`; host step `renamegrow`).
- **A remover for one format is not a remover** — removing one name of a hard-linked file called the
  *shortform* remover, so outside a small directory it answered ENOENT: no file with two links could lose
  one in `/bin`. `xfs_dir_remove` dispatches by format (host step `renamereplace`, short, block and leaf).
- **A name's place in an in-inode directory is the first gap, not past the last** (2026-12-25) — each entry
  carries the offset it would have in a block; a new one took the last entry's plus its size, whatever had been
  removed below, so a directory whose names come and go (seven will do) climbed past a block's end: `xfs_repair`'s
  "offsets too high", and Linux would refuse the directory. Entries stay in offset order and the first gap that
  fits is taken (`sf_gap_for`); none inside a block: the directory becomes a block directory, as on Linux. Found
  by the first load that ran for minutes on one directory (host step `sfchurn`).
- **A new chunk's free inodes carry their whole number** (2026-12-25) — the number in the group alone was stamped,
  right only in group 0. Every fixture of `prog_qemu_test.sh` was made with the old minimal mkfs options and was
  never judged afterwards; the first default image judged by `xfs_repair -n` after a kernel run said "inode
  identifier mismatch". **A test that makes an image and does not judge it afterwards tests half.**
- **FAT is the boot partition** (`src/core/fat/`, `kernel/fatmount.c`): judged by `fsck.fat -n` and mtools
  (`fat_write_test`); `volumes_resolve` returns NULL with `within` NULL for a FAT path, so nothing falls
  back to the root XFS for `/boot`.

**Method — instruments and tests**
- **Every new syscall gets a hostile case, and every new CVE class a test** (Rule 25.2) — in
  `minikern.hostile`'s program or `sigframe.elf`; a refusal that only shows as an exit code is not evidence
  (a frame written over kernel memory still exited 127) — require the kernel's own refusal line.
- **A parser of untrusted input gets a fuzzer, not only hand-written hostile cases** — the first XFS run
  found the superblock's log fields used as shift counts before validation; `gen_fuzz_c.sh`, crashers kept.
- **`suite.py` rebuilds the image before every case** — a half-made edit in the tree reaches the board
  mid-batch; stage kernel changes elsewhere during a run. Batch logs overwrite by section: `-o` per case.
- **The emulator (and a synthetic fixture) agrees with whatever you believed** — the board is the gate;
  a real `mkfs.xfs` image found nine v4 defects the fixture could not.
- **A fix and its control belong in the same run on the same machine** — `MADV_DONTNEED` was claimed,
  retracted on QEMU, confirmed by the board control failing within ten rounds.
- **A rate over fewer runs than its reciprocal is not a rate** — 0 in 20 with `smp=off` was exposure;
  a lever that changes the workload is not a control (`smp=off` also changed `NumCPU`).
- **A reproducer beats a theory** — a program that allocates while doing the failing operation took 1/30 boots to 1/s.
- **Ask what the test would do if the code were wrong; if "pass", it is not a test** — a canary never preempted,
  a re-read of a page already faulted in, a check run only as the first program, a sleep shorter than its work.
- **A suite's expectations come from the program's own exit paths** — bitmask exits read as six fake regressions;
  pin a range, not an exact number (the free-page count tracked code size).
- **A test or fake that encodes an assumption protects the assumption** — a fake clock hid 3 of 5 failing points.
- **An instrument's own race can look like the bug** — `check_the_frame_is_clean` holds the lock, not the page.
- **A detector must count the noun it claims and be read at the right moment** — trap frames nest; counters
  printed before any program ran proved nothing. Its blind spots go in its comment.
- **Print what the theory is about, in the run that tests it; refusals carry their numbers** — four
  elimination runs found nothing, one numeric refusal named the bug.
- **A filter that cannot show a crash makes every crash a mystery** — `^gmac:` hid `PANIC: load page fault`.
- **An instrument you can ask beats a kprintf per boot** — `tools/boardfs` found a stale `/var` (mode 00)
  in one command after four runs; test its guards off the comfortable case (root `/` → `//`).
- **Check the build's exit status as its own step** — `bazel build | grep` returns grep's status; the board ran the old image.
- **Build the target whose output you ship** — `:minikern_board` is the image; `:minikern_board_elf` is its
  symbol-bearing twin. Building only the twin left the deploy copying the previous image, and four new features
  "failed" on the board at once (2026-12-15). One deploy step builds the image it then copies.
- **Build the fixture before writing down what is broken** — a RAM-disk `mkfs.xfs` fixture corrected two gap descriptions.
- **Test payloads are neither zeroes nor random** — random did not compress and overran `unzip`; zeroes prove no read.
- **A status list that lags the code misleads** — stale "unsupported" entries reached a user-visible mount message.
- **A jumper beats a loopback** (another pin proves the level left the pad); **an unbelievable reading is the
  worst case** — −264 °C sent the ARM governor to the top.
- **An anchored console pattern must allow the trailing CR.**
