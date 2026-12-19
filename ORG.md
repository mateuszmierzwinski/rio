# RIO Organization — Reconnaissance Reference

Companion to `CLAUDE.md`. `CLAUDE.md` holds the **rules**. This file records **how the repository
is actually wired**. It describes and does not prescribe: where the two disagree, `CLAUDE.md` wins and this
file is corrected. Record new, generally useful facts here: a convention, an infrastructure fact, a pitfall.
Project-specific detail belongs in the project's own `CLAUDE.md`/`TASK.md`.

RIO was split out of `$MONOREPO` (`~/Dropbox/Monorepo`) on 2026-12-17. That repository's `ORG.md` remains
the long-form record of the estate (deployment hosts, SSO, the full pitfall list). The parts that matter
here are condensed below.

---

## 0. Invariant — the tree always builds

```bash
bazel build //...        # green before your change; if it is red after, the delta is yours
bazel test //...         # host tests; board (HIL) and QEMU suites are tagged manual
```

Do not "fix" a red build by editing `MODULE.bazel`, `go.work` or another project unless the breakage is
proven to originate there. The usual local causes are:

- a missing `embedsrcs` entry
- a `srcs` list out of step with the files on disk
- a wrong `importpath`
- a dependency missing from `go.mod`, `go.work` or `use_repo`

## 0a. Version control

- Git, branch `main`, remote `origin` = `git@github.com:mateuszmierzwinski/rio.git`. Pushing publishes,
  so push only when asked.
- The repository lives on `~/ExtDrive/RIO`, **not** in Dropbox, so Dropbox's case-collision rule does not
  apply. Still, name output directories `out/` or `dist/`, never `build/` next to a `BUILD` file: the
  tree may move into Dropbox one day.
- **Local-only directories** (gitignored, never synced):
  - `concept/`: this computer's notes and concepts
  - `prebuilt/`: built artifacts (below)
  - `.cache/`: ccache (§3)
  - `tools/secscan`: a symlink to `$MONOREPO/tools/secscan`
  - `firmware/`: the Imagination blob, fetched, never committed

## 1. Layout

```
RIO/
├── MODULE.bazel  go.work  version.bzl (RIO_VERSION)  .bazelrc  .bazelversion
├── CLAUDE.md  ORG.md  README.md  LICENSE (MIT)
├── gen_security_posture.sh  gen_fuzz.sh          # gates (CLAUDE.md Rule 29, fuzzing)
├── kernel/                 # minikern — was $MONOREPO/src/c/experiments/riscv_minikern
├── userland/quokkaos/      # QuokkaOS — was $MONOREPO/src/go/quokkaos
├── userland/rootfs/etc/    # the board's /etc — was $MONOREPO/src/go/tools/binnacle/deploy/minikern/etc
├── tools/{netfs,boardfs,qmc}/   # was $MONOREPO/src/go/tools/<name>
├── tools/planview/         # the plan dashboard and validator
├── lib/go/{sealed,termkit,langkit}/   # was $MONOREPO/src/go/lib/<name> (langkit: lexer only)
├── third_party/c/{musl,compiler_rt_builtins}/
├── testdata/fuzz/          # central fuzz corpus: kernel/, userland/quokkaos/...
├── docs/plan/devplan.csv   docs/gpu/GPU_BRINGUP_TASKS.md
└── prebuilt/  concept/     # local only
```

**Path rewrite on import (2026-12-17):**
- Labels: `//src/c/experiments/riscv_minikern` became `//kernel`, `//src/go/quokkaos` became
  `//userland/quokkaos`, and `//src/go/tools/X` became `//tools/X`.
- Go import paths and modules: `mattmierzwinski.com/src/go/...` and
  `github.com/mmierzwinski/monorepo/src/go/lib/...` both became `mattmierzwinski.com/rio/<new path>`.
- `MONOREPO_VERSION` became `RIO_VERSION`.
- Scripts that reached the root by counting `../` were re-counted.

Text in the copied docs that still says `$MONOREPO/...` refers to the monorepo on purpose: the blog,
Binnacle, the SSO and other projects stayed there.

## 2. Go modules

Every Go project has its own `go.mod` (module path = `mattmierzwinski.com/rio/<path>`), and every module
is listed in `go.work`. `MODULE.bazel` reads `go.work` (`go_deps.from_file`), so third-party versions are
**one set for the whole repository**. The kernel's Go test programs (`kernel/src/userland/*`) have no
`go.mod`; Bazel resolves them by importpath.

To add a module:
1. Create `go.mod`.
2. Create a root `BUILD` with `exports_files(["go.mod"])`.
3. Create `go.sum`: run `GOWORK=off GOFLAGS=-mod=mod go mod tidy -e` in the module. `-e` because imports
   of sibling RIO modules cannot resolve standalone.
4. Add the module to `go.work`.
5. Add any new third-party repo to `use_repo` in `MODULE.bazel`.

Versions at the split:

| Dependency | Version | Notes |
|---|---|---|
| gin | v1.10.0 | quokkaos `statsd` |
| x/crypto | v0.61.0 | |
| x/sys | v0.51.0 | |
| grpc | v1.83.2 | netfs |
| protobuf | v1.36.11 | netfs |
| x/net | v0.64.0 | indirect |
| x/text | v0.45.0 | indirect |

In the monorepo, gin, grpc and protobuf reached these projects through *other* projects' `go.mod` files.
Here they are declared where they are used.

## 3. Bazel

- **BUILD files are hand-maintained. Never run gazelle.** The gazelle module provides `go_deps` and
  nothing else.
- `srcs` lists are explicit and alphabetical. `glob` is used for `embedsrcs` assets only.
- Black-box suites (`test/e2e`, `test/cve`) are `size = "large"` and take the code through `deps`.
- Board binaries are pure-static Go cross-built for riscv64 (`goos = "linux", goarch = "riscv64"`,
  `pure = "on", static = "on"`). The kernel is C, built by its own toolchain (§4).
- **ccache:**
  - `/usr/lib64/ccache` is on this machine's `PATH`. Inside Bazel's sandbox ccache cannot write
    `~/.cache/ccache` and fails with `ccache: error: Read-only file system` (building `runtime/cgo`).
  - `.bazelrc` therefore points ccache at `%workspace%/.cache/ccache` (gitignored) and makes that one path
    writable in the sandbox.
- A second Bazel server (`--output_base=…`) repoints `bazel-bin` and the other symlinks. Pass
  `--symlink_prefix=/` when running one beside another.
- `bazel-bin` follows the most recent configuration. Rebuild a target right before copying it out, and
  ask `bazel cquery --output=files <label>` where a pure/static binary landed.

## 4. The kernel toolchain (kernel/toolchain)

- **clang + lld, not gcc.** Fedora has no installable riscv64 cross gcc without root, and clang is a cross
  compiler by construction.
- `CLANG_INCLUDE` is `/usr/lib/clang`, the root rather than a version directory: 21 on Fedora 43, 22 on
  Fedora 44.
- `toolchain/ld_lld.sh` runs whichever lld the host has.
- GNU `ar`/`nm` handle RV64 objects. `objcopy`/`objdump`/`strip` deliberately fail: OpenSBI/U-Boot load
  the kernel ELF directly.
- musl and compiler-rt builtins are built from `third_party/c/` for the board's C programs
  (`musl_binary`).
- The plan's **track B1** replaces this for userland C/C++ with a pinned `riscv64-linux-musl` GCC
  (musl-cross-make) carrying libstdc++. The kernel stays on clang.

## 5. Testing, fuzzing, coverage

| Kind | Location |
|---|---|
| Kernel host tests | `kernel/test/*_test.c` |
| QEMU suites | `kernel/test/*_qemu_test.sh` |
| HIL suite | `kernel/test/hil` and `hil_test.sh` |
| CVE suite | `kernel/test/cve` |
| Static analysis | clang-tidy, cppcheck and the clang analyzer scripts |
| QuokkaOS unit tests | per package |
| QuokkaOS e2e | `userland/quokkaos/test/e2e`, which boots the board's `/etc` from `userland/rootfs` on the host |

- **Mocks:** gomock through `bazel run @org_uber_go_mock//mockgen`. It is not in `use_repo` yet; add it
  when the first generated mock arrives. Hand-written fakes remain valid.
- **Fuzz corpus:** `testdata/fuzz/<package path>/`, staged by `//testdata/fuzz:fuzz_corpus.bzl`.
  `./gen_fuzz.sh <label> <FuzzName> [time]` runs a fuzz target and harvests what it finds.
- **Coverage:** each project's `gen_coverage.sh`. Go: `bazel coverage` LCOV converted to a coverprofile
  in `coverage.out`. Kernel: `coverage.lcov` plus a summary.
- **Binnacle is the code-quality tool** (CLAUDE.md Rule 24, operator's decision 2026-12-17).
  - On this laptop it runs as the systemd **user** service `binnacle`
    (`~/.config/systemd/user/binnacle.service`):
    - web UI, API and HTTP scanner transport on `127.0.0.1:8131`
    - gRPC on `127.0.0.1:8132`
    - data (database and `secret.key`) in `~/.local/share/binnacle`
  - The binaries are `~/.local/bin/binnacle` and `~/.local/bin/binnacle-scanner`, built in `$MONOREPO`
    (`bazel build //src/go/tools/binnacle/cmd/...`). The source stays in the monorepo. Rebuild and
    reinstall them when Binnacle changes there.
  - First start prints a one-time setup code
    (`journalctl --user -u binnacle | grep 'setup code'`). The administrator is created at
    `http://127.0.0.1:8131/setup` by the operator.
  - Scan with `./gen_binnacle.sh <project>` after `gen_coverage.sh`. The token goes in
    `binnacletoken.txt` at the root (gitignored).
  - **Scanner release key** (the server's ed25519 *public* key; scanner self-updates must be signed with
    it): `cKpO45KwY8De03qQK5f6b4l71Q2s8obw20ntqYsJPe8=`. The scanner pins it at login:
    `binnacle-scanner login -server http://127.0.0.1:8131 -grpc 127.0.0.1:8132 -release-key <key> -token`.
    The key changes if `~/.local/share/binnacle` is recreated.
  - A user unit runs only while the operator is logged in (linger off).
  - Project keys are `rio.<path with dots>`, so RIO never overwrites the monorepo's projects on a server
    both report to.
- **SonarQube** (`http://192.168.86.242:9000`, `sonartoken.txt`) is optional in RIO, a second opinion
  only. `gen_security_posture.sh` reports both, with Binnacle as the gate.

## 6. Hardware-in-the-loop

- **Board:** a VisionFive 2 (JH7110, BVNC `36.50.54.182` GPU). It boots over UART plus an ESP32 bridge
  that handles power and reset (`kernel/docs/WIFI_BRIDGE.md`, `kernel/test/hil`).
- **Workstation:** `192.168.86.119`, the GPU box with the HIL rig. It serves the board's root over NetFS:
  `netfsd -dir ~/vf2/<root> -addr 192.168.86.119:<port>`. The kernel's command line is
  `minikern.netfs=<ip>:<port> minikern.netroot minikern.init`.
- **Built artifacts:** `~/vf2` on the workstation holds the built roots, disk images and test ELFs. They
  were copied to `prebuilt/vf2-119/` on 2026-12-17 (646 MB, gitignored): `netroot/`, `quokkaroot/`,
  `blogroot/`, `card/`, `*.img.gz` test volumes, `minikern.bin`, `init`, `qmcd`, `boardfsd` and the
  `*.elf.elf` test programs.
- **Copies are snapshots.** Rebuild from source before trusting one.
- **Board ports (99xx):** `boardfsd` 9900 and `qmcd` 9910. Both are unauthenticated bench instruments on
  the LAN.
- **Other ports:**
  - `netfsd`: framed protobuf on 8081 (or the port given per root, e.g. 8084), gRPC on 8082
  - `planview`: 8088 by default

## 7. Operator environment (the laptop, 192.168.86.242, Fedora 44)

| Tool | State |
|---|---|
| `bazel` | bazelisk at `$MONOREPO/tools/basilisk/bazel` (on `PATH`). `.bazelversion` pins 9.2.0 |
| Host `go` | **1.26.11** (Fedora ships nothing newer), older than the workspace's `go 1.27.0`. **Never use it in RIO.** Use `tools/go/go` instead: it runs the SDK `MODULE.bazel` pins (1.27.5, already downloaded by Bazel). For a shell: `PATH="$PWD/tools/go:$PATH"`. `gen_security_posture.sh` does this itself. With the host `go`, `go vet` and the other scanners see no packages and read as clean |
| clang 22, lld 22 | the kernel toolchain |
| ccache | on `PATH`, configured for the sandbox (§3) |
| Scanners | `tools/secscan`, symlinked to the monorepo's |
| Mainline Linux build tools for the board, `qemu-system-riscv64` | **check before relying on them**; the plan's tracks A and B need them |
| SMS notifications | `/tmp/sms_notify`, ≤ 140 chars, only while the operator is logged in |

## 8. Pitfalls carried over (from $MONOREPO ORG.md §12)

- **A zero-byte read on a tty or char device is not EOF.** Go maps it to `io.EOF`. Use
  `syscall.Read` on the fd.
- **A skipped test reports PASS, and Bazel caches it.** For HIL/QEMU tiers use
  `--nocache_test_results` and check with `--test_arg=-test.v` that the cases ran.
- **A file named `*_linux.go`, `*_riscv64.go`, `*_js.go` … is a build constraint, not a name.**
- **`go work sync` rewrites every module's go.mod.** Snapshot them before running it.
- **Copying out of `bazel-bin` right after `bazel coverage`** gives you an instrumented binary.
- **A Go program as PID 1 in a bare root** has no zoneinfo (import `time/tzdata`) and no CA bundle.
- **Perl `-pi` with non-ASCII replacements double-encodes the file.** Use the editor tool.

## Reaching the board from elsewhere (since 2026-12-19)

Away from the home network, the workstation (192.168.86.119) is `10.9.0.20` on the VPN, and the board, its bridge and
the image server are reached through it. `tools/hil/at_home.py <command>` runs a board tool in a private network
namespace where the home addresses exist and are tunnelled there, so no tool needs a second configuration:

```
tools/hil/at_home.py tools/linux/boot_board.sh linux
./gen_goregress.sh          # and tools/hil/hang_dump.sh: they wrap themselves (tools/hil/wrap.sh)
```

- **Never run a board tool unwrapped from another network.** `192.168.86.x` is then whatever that network makes of it.
- Build first: inside the wrapper there is no internet and no Bazel server.
- `kernel/test/on_workstation.sh` runs the QEMU tests there (the laptop has no QEMU).
- A board that does not answer is asked why first: `tools/hil/hang_dump.sh` (the Go gate calls it). It stays stopped
  afterwards, until a power cycle.
