# Go regression suite — what works today (plan B6.1)

Go is first-class in RIO: everything listed here worked on the board before tracks B, K and C started,
and must keep working after every kernel or userland change (`docs/gpu/GPU_BRINGUP_TASKS.md` §1, rule 6).
This file is the inventory the suite (B6.2–B6.5) is built from. **Matt confirms it** (B6.1 is owned by
both); additions go at the end of the relevant section with a date.

Inventory taken **2026-12-18** over SSH from the installed system, after a power-cycle through the bridge
relay (`kernel/test/hil/board.py` `bridge_rail`).

## The system under test

| What | Value |
|---|---|
| Board address | `192.168.86.20` (bridged onto Wi-Fi by the Purple TestBed Bridge; console `192.168.86.29:2323`, power relay `:4242`) |
| Kernel | `minikern version 1.0 (riscv64, rv64gc) #1 SMP`, `/boot/minikern.bin` 795,137 bytes (2026-12-17 11:41); 37 earlier images kept as `minikern.bin.prev-*` |
| Boot | from the NVMe: `nvme0n1p1` FAT `BOOT` at `/boot`, `nvme0n1p2` XFS `ROOT` at `/` (119 GiB, 225 MiB used). **The NVMe also holds Matt's data**: tests write only under `/tmp` and their own paths |
| Userland | QuokkaOS (`uname -a`: `minikern binnacle 1.0 QuokkaOS riscv64 QuokkaOS`) |
| Memory, harts | 8 GiB (`MemTotal 8388608 kB`), 4 U74 harts (`/proc/cpuinfo`) |
| Access | `ssh root@192.168.86.20` with the laptop's key (QuokkaOS `sshd`, public-key only) |

## Boot and services (OpenRC port)

| Runlevel | Service | Check that it works |
|---|---|---|
| boot | `hostname` | `hostname` answers the configured name |
| boot | `timesyncd` | clock set (`date` is current) |
| default | `sshd` (`:22`) | a login runs a command and returns its output |
| default | `qmcd` (`:9910`, `qmcd 1.0.1797029989`) | `GET /` answers `{"api":1,...}` JSON |
| default | `statsd` (`:8088`) | `GET /` answers HTTP 200 |
| masked | `binnacle` (`1.0.0`, `:8131`/`:8132`) | not started by default (`/etc/runlevels/masked`); runs when enabled |

`rc-status` lists both runlevels with every service `started`.

**Removed 2026-12-18**, with Matt's confirmation:
- the `*.toml` service files from before the OpenRC port, with their four links in `default` (init skips
  `.toml` names, `internal/runlevel/runlevel.go`);
- a throwaway `zztest` init script and its `conf.d` (`supervise-daemon` test, `:9919`, never enabled).

`rc-status` afterwards: unchanged, every service `started`.

**Confirmed by Matt 2026-12-18** as the regression baseline.

## Programs (all stock gc Go `linux/riscv64` binaries)

- **Shell and init:** `/sbin/init` (QuokkaOS init), `/bin/sh` (the POSIX shell), `/sbin/openrc`, `openrc-run`,
  `rc-service`, `rc-status`, `rc-update`, `start-stop-daemon`, `supervise-daemon`, `/sbin/reboot`.
- **Editor and pager:** `nanog` 1.0 (`/bin/nano` links to it), `less`, `more`.
- **coreutils** (multicall): `arch base32 base64 basename cat chgrp chmod chown cksum comm cp cut date dd df
  dirname du echo env expand expr factor false fold grep (egrep, fgrep) groups head hostname id install
  join kill link ln logname ls md5sum mkdir mktemp mv nl nohup nproc od paste printenv printf pwd readlink
  realpath rev rm rmdir sed seq sha1sum…sha512sum shuf sleep sort split stat sum sync tac tail tee touch tr
  true tty uname unexpand uniq unlink wc whoami yes`.
- **Network tools** (`nettools`): `ping`, `netstat`, `ifconfig`, `arp`, `route`.
- **System:** `top`, `xfscheck`, `sshd`, `statsd`, `qmcd`, `timesyncd`, `binnacle`.
- **Test programs left in `/root`:** `oomgo`, `vforkfail` (kernel regressions, see `kernel/CLAUDE.md` §5).

## Kernel interfaces Go programs use today

- `/proc`: `cpuinfo klock loadavg meminfo mounts net ps self stat thermal uptime version volumes` and
  per-pid directories. **Not present:** `/proc/cmdline` (B4 adds the `/proc` entries musl and Mesa need).
- Filesystems: XFS read/write root, FAT `/boot`, `synthfs` for `/proc`, `/sys`, `/dev`.
- NetFS (`minikern.netfs=<host>:<port>`, served by `tools/netfs` `netfsd`): available as a boot option,
  **not mounted on the installed system**.

## Not working or not present today

- **On-device Go builds:** no Go toolchain on the board (no `/usr`). Not a regression target.
- **The blog service:** not on this root (it lives in the `blogroot` image, `prebuilt/vf2-119/blogroot`).
  Not a regression target until it is installed again.
- `df` prints `df: /proc: Operation not supported` for the synthetic filesystems and then lists the real
  ones (cosmetic; noted, not a regression).

## The kernel's own board suite

`kernel/test/hil/suite.py` holds **71 boot-time cases** (memory, process model, hostile syscall arguments,
swap, file mappings, stock Go binaries off the card, the §0 corruption reproducer and its control, XFS,
networking, display). They boot a freshly built kernel through U-Boot; the B6 suite is about the
*installed system* staying healthy, and runs the relevant subset of these beside it.

## What the B6 suite checks (B6.2–B6.4)

1. **B6.2:** after boot, every service above reports `started` (`rc-status`) and answers on its port.
2. **B6.3:** NanoG opens a file, edits, saves, and the reopened file has the edit (driven over an SSH pty).
3. **B6.4:** every Go binary above runs its `-version`/`--help`/health path and exits as expected.
4. **B6.5:** one command runs all three and writes a JSON result with an exit code.
5. **A native window opens** (added 2026-12-28 with Matt's OK): a program of RIO's own toolkit (`rio-settings`)
   is started and its window must appear in the display server's list (`/run/displayd.windows`). The suite
   opened none before, and a kernel fault that left every native program without a window passed it for a day.
