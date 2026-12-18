# RIO

An operating system for the **StarFive VisionFive 2** (JH7110, four SiFive U74
RISC-V cores), built from scratch and kept in one Bazel monorepo. MIT licensed.

RIO is three things that grow together:

- **minikern** (`kernel/`): a kernel written from scratch in C. It copies no
  Linux code but implements Linux's system-call interface, so stock
  `GOOS=linux GOARCH=riscv64` Go binaries run on it unchanged. It runs in
  S-mode under OpenSBI on the board and in QEMU. It already does SMP on all four
  harts, Sv39 paging with copy-on-write `fork`, signals, futexes, epoll, TCP/IP
  over the board's GMAC, NVMe, SD, XFS read/write, NetFS, pseudo-terminals,
  dynamic ticks, and a framebuffer with HDMI scanout.
- **QuokkaOS** (`userland/quokkaos`): the userland, written in Go. It has init and
  an OpenRC port (`openrc`, `openrc-run`, `rc-service`, `rc-update`,
  `supervise-daemon`), a POSIX shell, coreutils, NanoG (the editor), `sshd`,
  `statsd`, `timesyncd`, `vncd` and the `fssd` file service.
- **Tools** (`tools/`) for the hardware-in-the-loop setup and the plan:
  - `netfs`: the host's file server, which the kernel mounts at `/net` or as `/`
  - `boardfs`: the board's file service
  - `qmc`: the Quokka Management Console
  - `planview`: the plan dashboard

## Where it is going

Go stays a first-class language. Everything that runs today must keep running,
and a Go regression blocks any change. On top of Go, RIO is adding:

1. **A musl + libstdc++ userland** (track B). This covers C and C++ alongside
   Go, with the full pthread `clone`, futex and signal surface, dynamic linking
   (`PT_INTERP`, `dlopen`, TLS) and exception unwinding.
2. **Kernel infrastructure taken from BeOS/Haiku** (track K):
   - named kernel objects
   - **areas**, a named, refcounted memory object with lock modes and cache
     attributes
   - **KDL**, a kernel debugger on the UART with a machine-readable protocol
     and a host tool, so a hang is diagnosed before the board is power-cycled
3. **The PowerVR BXE-4-32 GPU** (tracks A, C, D). The unmodified Mesa
   Imagination Vulkan driver should run natively on RIO through a minikern port
   of Linux's `drm/imagination` driver with the identical uAPI. Mainline Linux
   on the same board is brought up first (track A). It is the oracle: every
   minikern GPU step is diffed against a golden Linux trace, ioctl sequence,
   register log and checksum.
4. **Presentation** (track E): offscreen rendering into the framebuffer first,
   then KMS scanout, a Vulkan compositor, and GL through Zink.

The ground rules are:

- One unknown at a time: never debug the GPU and the kernel together.
- Nothing GPL is copied. Only files dual-licensed MIT are ported, and they keep
  their copyright lines.
- The firmware blob is never committed.
- PMIC voltages are never touched.

## The plan, and how progress is reported

- **`docs/plan/devplan.csv`** is the plan and the only place status lives. It
  is organized as tracks, then tasks, then subtasks and gates, with
  dependencies, owner, size, status, dates, evidence and dated notes.
- **`docs/gpu/GPU_BRINGUP_TASKS.md`** explains each track, the rules for
  updating the CSV, and the references.
- **`tools/planview`** validates the CSV and serves a read-only dashboard
  showing progress per track, the gates, and what is ready, blocked or in
  progress.

```sh
bazel run //tools/planview -- -check "$PWD/docs/plan/devplan.csv"       # must exit 0 before a commit
PLANVIEW_TOKEN=… bazel run //tools/planview -- -csv "$PWD/docs/plan/devplan.csv" -listen 0.0.0.0:8088 -title RIO
```

Attempts and findings for the GPU bring-up are logged in
`docs/gpu/BRINGUP_LOG.md`, and pinned versions are recorded in
`docs/gpu/versions.md`.

## Layout

| Path | What |
|---|---|
| `kernel/` | minikern: `src/` (arch, board, core, drivers, kernel, lib, userland test programs), `test/` (host, QEMU, HIL, CVE, fuzz), `toolchain/` (clang RV64 cross toolchain), `docs/` |
| `userland/quokkaos/` | QuokkaOS: commands in `cmd/`, packages in `internal/`, `fssd/`, the e2e suite in `test/` |
| `userland/rootfs/etc/` | the board's service scripts (`init.d`, `conf.d`, runlevels) |
| `tools/` | `netfs`, `boardfs`, `qmc`, `planview` |
| `lib/go/` | shared Go libraries: `sealed`, `termkit`, `langkit/lexer` |
| `third_party/c/` | musl and compiler-rt builtins, built from source for the board |
| `testdata/fuzz/` | the central fuzz corpus |
| `docs/plan/`, `docs/gpu/` | the plan and the GPU bring-up overview |
| `prebuilt/` | built artifacts from the workstation, kept locally (gitignored) |

Still to come, as the plan reaches them: `tests/gpu`, `tests/cxx`,
`refs/linux-oracle`, `patches/` and `firmware/` (fetched, never committed).

## Building

Bazel is the only build: `bazel build //...` and `bazel test //...`.

- The Go SDK is downloaded and pinned in `MODULE.bazel`.
- The kernel cross-compiles with the host's clang and lld (`kernel/toolchain`).
- Booting is covered in `kernel/docs/BOOTING.md` (SD card, NVMe, NetFS) and
  `kernel/docs/quick_run.md`.

Rules for contributors (human or agent) are in `CLAUDE.md`. How the repository
is wired is described in `ORG.md`.

## History

minikern began as `arm_minikern` on an Allwinner H3
([github.com/mateuszmierzwinski/arm_minikern](https://github.com/mateuszmierzwinski/arm_minikern)).
It moved to RISC-V and then grew up inside a larger monorepo together with
QuokkaOS. RIO is where the two continue as one operating system.

The name is provisional: "RIO" collides with RISC OS and with Plan 9's `rio`.
Plan item X2.2 records that decision.
