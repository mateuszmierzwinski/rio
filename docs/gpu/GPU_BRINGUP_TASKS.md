# riscv_minikern (RIO): PowerVR BXE-4-32 GPU bring-up + musl userland

This file is the overview for Claude Code: context, rules, references and what each task means.

- **The detailed plan and all status tracking live in `docs/plan/devplan.csv`.** It holds every subtask (A1.1, A1.2, ...) with dependencies, owner, size, status, dates, evidence and notes. Task IDs in this file (A1, B2, ...) match the CSV.
- Log every attempt in `docs/gpu/BRINGUP_LOG.md`.

```
Track P (plan tooling) ── first
Track A (Linux oracle) ─────────┐
Track B (musl + libstdc++) ─────┼──► Track C (pvr driver in minikern) ──► Track D (Mesa on minikern)
Track K (kernel infra:          │                                              │
         names, areas, KDL) ────┘                                              ▼
                                                            Track E (presentation, separate)
Track X: backlog and open decisions (nothing starts before GATE-D, except Matt's decisions)
```
Tracks A, B and K can run in parallel. Track C needs GATE-K first.

## Plan tracking (rules for Claude Code)

The dashboard is `tools/planview`: `go run ./tools/planview -csv docs/plan/devplan.csv`, then open http://127.0.0.1:8088/. Matt runs it as a service so he can follow progress in a browser.

1. **The CSV is the only place status lives.** This file has no checkboxes. Don't track status anywhere else.
2. **Columns you may change on existing rows:** `status`, `started`, `finished`, `evidence`, `notes`.
   - Never change an `id`, reorder or rename columns, or delete a row. Use `dropped` instead of deleting.
   - Changing `title`, `done_when` or `depends_on` needs Matt's OK; record it in `notes`.
3. **Status values:**
   - `todo`, `doing`, `blocked`, `done`, `dropped`, `later`.
   - `later` means parked in the backlog. Don't start those rows.
4. **When you start a row:** set `doing` and `started` (YYYY-MM-DD).
5. **When you finish a row:**
   - Set `done` and `finished`.
   - Set `evidence`: a commit hash, a path under `refs/` or `docs/`, or a BRINGUP_LOG.md anchor.
   - Only mark it done once its `done_when` is actually verified.
6. **When you're blocked:** set `blocked` and add a note saying why and what would unblock it.
7. **Notes are append-only:** `YYYY-MM-DD: text` entries separated by ` | `. Never rewrite an earlier note.
8. **Conditional rows** (notes start with `Conditional:`): when the condition doesn't happen, set them to `dropped` with a note saying why.
9. **Splitting work:**
   - A row that turns out bigger than `L`, or that hides several steps, gets split.
   - Add new `sub` rows under the same task with the next free number (e.g. A7.12). Mark the original row `dropped` with the note `split into ...`, or keep it as the final integration step.
10. **Choosing what to do next:** pick from the dashboard's **Ready** list (`todo` with every dependency `done` or `dropped`). Unless Matt says otherwise, prefer track order P, A/B/K, C, D, and within a track go by file order.
11. **Gates (`GATE-*`):** set to `done` only after verifying the gate's `done_when` and recording evidence. If a gate fails, report it to Matt; don't work around it.
12. **Committing:** commit CSV changes in the same commit as the work they describe. Before every commit, `go run ./tools/planview -check docs/plan/devplan.csv` must exit 0. Treat its warnings as things to fix.
13. **Rows owned by `matt`:** Claude never marks these done. For rows owned by `both`, Claude does its part and leaves a note for Matt.

---

## 0. Context (read first)

- **Board:** StarFive VisionFive 2, JH7110 SoC.
- **GPU:** Imagination PowerVR BXE-4-32 MC1, BVNC `36.50.54.182`.
- **Kernel:** `riscv_minikern`. It is written in C, MIT-licensed, implements the Linux syscall ABI and runs in S-mode under OpenSBI.
- **Userland:** Go stays a first-class, fully supported language. The OpenRC port, NanoG (the Nano port in Go) and the other Go services work out of the box today and must keep doing so. musl plus libstdc++/libgcc_s, from the same GCC toolchain, adds C/C++ **alongside** Go. Nothing replaces Go.
- **Goal:** the unmodified Mesa PowerVR Vulkan driver runs natively on minikern via musl. It talks to a minikern port of Linux `drm/imagination` (the "pvr" driver) through the identical uAPI in `include/uapi/drm/pvr_drm.h`.
- **State of BXE-4-32 in the open stack (Dec 2026):**
  - Firmware is published in Imagination's linux-firmware repo as `powervr/rogue_36.50.54.182_v1.fw`.
  - Mesa (>= 25.3) has device info for this core, but support is unofficial and comes with no guarantee.
  - The Linux pvr kernel driver officially supports only AXE-1-16M, BXM-4-64 and BXS-4-64.
  - No public report of BXE-4-32 rendering on the VF2 has been found. Expect bugs in device info or firmware config.

## 1. Ground rules

1. **One unknown at a time.** Bring up the GPU on mainline Linux first (Track A). After that, Linux is the oracle: every minikern GPU step needs a golden artifact from Linux to diff against. Never debug the GPU and minikern at the same time.
2. **Licensing:**
   - Files in `drivers/gpu/drm/imagination/*` carry `SPDX: GPL-2.0-only OR MIT`, so they may be ported into minikern under MIT.
     - Keep the Imagination copyright line in every derived file and set SPDX to MIT.
     - Check each file's SPDX header before porting it. A file without the MIT option must be reimplemented from its behaviour, not copied.
   - Linux DRM core and helpers (drm_gem, drm_syncobj, drm_mm, drm_sched, ...) are mostly GPL. Do **not** copy them; write minimal minikern equivalents.
   - Mesa, libdrm and Vulkan-Loader are MIT or Apache. Use them unmodified where possible and keep any patches as separate `.patch` files.
   - The firmware blob is under Imagination's binary licence. Never modify it and never commit it into the MIT tree. Fetch it at build time into `firmware/` together with its LICENCE/WHENCE.
3. **Hardware safety:** never change PMIC (AXP15060) voltages or regulator settings. Touch only the power domain, clocks and resets that Linux uses for the GPU.
4. **HIL:** use the existing loop: UART console plus the ESP32 bridge for power and reset. On every GPU hang, hard power-cycle and keep the UART log.
5. **Stop and ask the human when any of these happens:**
   - The firmware does not boot on Linux after all the checks in A5.
   - A file's licence is unclear.
   - A clock, reset or power value cannot be taken from Linux or StarFive's downstream tree.
   - Anything would require voltage changes.
6. **Go is first-class.** Every kernel change in Tracks B, K and C must pass the Go regression suite (B6) on HIL. A Go regression blocks the merge. If a musl need conflicts with Go runtime behaviour (clone flags, signals, futex, `/proc`), keep both working. Never trade one for the other.

## 2. References

- **Linux:**
  - `drivers/gpu/drm/imagination/`
  - `include/uapi/drm/pvr_drm.h`
  - `Documentation/gpu/imagination/`
  - `Documentation/devicetree/bindings/gpu/img,powervr-rogue.yaml`
- **Firmware:** https://gitlab.freedesktop.org/imagination/linux-firmware (branch `powervr`).
- **Mesa:**
  - `src/imagination/`: Vulkan driver, Rogue compiler, and `csbgen/` job-stream XML.
  - `docs/drivers/powervr.rst`
- **Rogue register descriptions:** https://developer.imaginationtech.com/solutions/open-source-gpu-driver/
- **StarFive downstream kernel** (VF2 SDK, JH7110 branch): GPU DT node and the `img-rogue` DDK kernel module.
  - Use it **only** for JH7110 platform glue (clocks, resets, power-domain sequencing) and for its register-dump helpers.
  - Its firmware interface belongs to the closed DDK. Never mix it with the upstream FWIF.
- **Known B-series gotchas** (imagination/linux-firmware issue #2):
  - Firmware heap layout can differ per BVNC. BXM-4-64 needed `ROGUE_FW_HEAP_MIPS_SHIFT` changed from 24 to 25.
  - When firmware won't boot, porting `RGXDumpRGXRegisters()` and `RGXDumpMIPSState()` from img-rogue helps.
- **Community:** `#powervr` on OFTC, and the issue tracker of imagination/linux-firmware.

---

## Track A: Linux oracle

- **A1 Kernel.**
  - Build mainline Linux (latest stable) for VF2 with `CONFIG_DRM_POWERVR=m`, debugfs and ftrace.
  - Boot to a shell from SD or NVMe with networking up.
  - *Done when* the board boots and `/sys/class/drm` exists.
- **A2 DT node.**
  - Check mainline `jh7110.dtsi` for a GPU node.
  - If there is none, write one. Take reg, interrupt, clocks, resets and power-domains from StarFive's downstream DT, and model the compatibles on the other B-series entries in `img,powervr-rogue.yaml`.
  - *Done when* the driver probes and logs GPU ID `36.50.54.182` read from the core ID registers.
- **A3 Support gate.**
  - If the tree has the `exp_hw_support` module parameter, set it. (It was added in v7.0-rc1, and a revert was proposed in May 2026.)
  - Otherwise add the BVNC locally.
  - Record which path you took in the log.
- **A4 Firmware.**
  - Install `rogue_36.50.54.182_v1.fw` into `/lib/firmware/powervr/`.
  - *Done when* dmesg shows the firmware loaded with its version, it reaches READY, and there are no health-check failures over 10 minutes idle.
- **A5 If the firmware fails,** check these in order:
  1. The firmware processor type (META, MIPS or RISC-V) the driver picks for this BVNC matches the firmware image header.
  2. Firmware heap shift and layout (see the gotchas in section 2).
  3. Port the register and MIPS-state dump helpers.
  4. Enable the firmware trace via debugfs.

  If all four are done and it still fails: **STOP**, write the findings to the log and ask.
- **A6 Linux userland.**
  - Build Mesa (>= 25.3) with the Imagination Vulkan driver: `-Dvulkan-drivers=imagination` (older trees call it `imagination-experimental`).
  - Pin the Mesa commit. Track B must use the **same** commit.
  - Also build Vulkan-Loader and Vulkan-Tools.
  - Check how Mesa's pvr winsys picks the device (DRM driver name and/or platform compatible strings). Add JH7110 if it's needed.
  - *Done when* `vulkaninfo` lists the GPU.
- **A7 Test ladder.**
  - Write small headless C programs in `tests/gpu/`: no WSI, output to raw/PPM files with checksums.

    | Test | What it does |
    |------|--------------|
    | T1 | Create and destroy an instance and a device |
    | T2 | Allocate a buffer, map it, write it, read it back |
    | T3 | Transfer: `vkCmdFillBuffer`, `vkCmdCopyBuffer` |
    | T4 | Compute shader that doubles an array |
    | T5 | Offscreen triangle into an image, read back |
    | T6 | Textured quad with blending |
    | T7 | Separable Gaussian blur compute shader at 1920x1080; record the time in ms |

  - *Done when* T1–T7 pass and the checksums are recorded.
- **A8 Golden traces.** For each test, save into `refs/linux-oracle/<test>/`:
  - `strace -f -v -X raw` output with full ioctl args, plus the list of every file Mesa and libdrm open (sysfs, /proc, /dev).
  - An ftrace function trace of `pvr_*`.
  - A register read/write log, using a temporary trace hook in the pvr register accessors.
  - The firmware trace and KCCB/FWCCB command dumps.
  - Output checksums.
- **A9 Optional dEQP-VK subset.** Run `api.info.*`, `api.smoke.*`, `memory.*` and `compute.basic.*` and save the pass/fail list as a baseline.
- **A10 Upstream candidates.** Prepare the DT node, BVNC enablement and heap fixes as patches. The human decides whether to send them.

**Gate A:** T1–T5 pass on Linux. If the firmware blocks this with no workaround, the project pauses. Do not try to "fix it in minikern".

---

## Track B: musl + libstdc++ port, so Mesa runs natively on minikern

musl already supports riscv64 upstream. libstdc++ and libgcc_s come from the same GCC built for `riscv64-linux-musl`, which is how Alpine does it. Mesa needs the C++ runtime: its build declares C and C++, and vulkaninfo and dEQP-VK are C++.

Here "porting" means four things: a toolchain, the kernel syscall surface, dynamic linking, and the C++ runtime's requirements on the kernel.

- **B0 Gap audit.**
  - Compare what minikern implements today with what musl, libstdc++ and Mesa need. Sources: the syscall set from A8, a musl hello world (static and dynamic), a pthread test, and the C++ test from B3a.
  - Output a table in `docs/gpu/syscall_gap.md` with columns: syscall, needed by, status.
- **B1 Toolchain.**
  - Build a pinned `riscv64-linux-musl` cross toolchain with C **and C++** enabled (musl-cross-make with GCC), producing musl, libstdc++, libgcc and libgcc_s for the target.
  - Hook it into the existing build (Bazel).
  - Don't mix C++ runtimes: no libc++ anywhere. Everything uses this toolchain's libstdc++.
  - *Done when* a static C hello world and a static C++ hello world (with exceptions and `std::thread`) both run on minikern.
- **B2 Syscall surface for musl.**
  - **Threads:** `clone` with the full pthread flag set (SETTLS, PARENT_SETTID, CHILD_CLEARTID, including the futex wake on thread exit); `set_tid_address`.
  - **Futex:** WAIT, WAKE and REQUEUE, private variants.
  - **Signals:** `rt_sigaction`, `rt_sigprocmask`, `sigaltstack`, `rt_sigreturn`, `tgkill`, and thread-directed delivery. musl uses an internal signal for cancel/synccall.
  - **Memory:** `mmap`, `munmap`, `mprotect`, `madvise`, `mremap`, `brk`.
  - **Time, randomness, polling:** `clock_gettime`, `getrandom`, `ppoll`, `pselect6`.
  - **Files:** `openat`, `newfstatat`, `statx`, `readlinkat`, `getdents64`, `faccessat`, `pipe2`, `dup3`, `fcntl`.
  - **Misc:** `ioctl` dispatch to char devices, `sysinfo`, `uname`, `prlimit64`, `sched_getaffinity`, `exit_group`.
  - Add `eventfd` / `timerfd` only if A8 shows Mesa uses them.
  - Extending a syscall the Go runtime already uses (`clone`, `futex`, the signal calls, `mmap`) must not change the behaviour Go relies on.
  - *Done when* a focused subset of musl libc-test and a pthread stress test pass, **and** the B6 Go suite is still green.
- **B3 Dynamic linking.** This is required because the Vulkan loader `dlopen()`s the Mesa driver.
  - The ELF loader must honour `PT_INTERP` and load `ld-musl-riscv64.so.1`.
  - auxv must contain AT_PHDR, AT_PHENT, AT_PHNUM, AT_BASE, AT_ENTRY, AT_PAGESZ, AT_RANDOM, AT_HWCAP, AT_SECURE and AT_EXECFN.
  - Support file-backed `MAP_PRIVATE|MAP_FIXED` mappings and `mprotect` for RELRO.
  - *Done when* a dynamic hello world works, and a `dlopen()` test of a `.so` with a constructor and a TLS variable works.
- **B3a C++ runtime (libstdc++).**
  - Install `libstdc++.so.6` and `libgcc_s.so.1` from the B1 toolchain into the rootfs.
  - Link Mesa, vulkaninfo, dEQP-VK and the tests **dynamically** against them.
    - There must be exactly one C++ runtime per process. vulkaninfo and the Mesa driver it `dlopen()`s are both C++, so they must share it.
    - Do not use `-static-libstdc++` in the Mesa driver.
  - What the C++ runtime needs from minikern:
    - **Exception unwinding** goes through `dl_iterate_phdr` and `PT_GNU_EH_FRAME`. Every loaded object's program headers and `.eh_frame` must be mapped correctly.
    - **Thread-safe static init and `std::thread`/`std::mutex`** use futex and pthreads (B2).
    - **`thread_local` destructors** run at thread exit. Thread exit must fully clean up and do the CHILD_CLEARTID wake.
  - Write a C++ test in `tests/cxx/` covering:
    - An exception thrown inside a `dlopen()`ed `.so` and caught in `main`.
    - Static constructors in a `dlopen()`ed library.
    - A `std::thread` + `std::mutex` + `std::condition_variable` stress loop.
    - `thread_local` with a destructor.
    - Basics of `std::string`, `std::vector`, `std::sort`, `std::unordered_map` and iostream.
  - *Done when* the test passes on minikern and its output matches the same binary run on Linux/musl (e.g. an Alpine riscv64 chroot on Linux).
- **B4 Filesystem expectations.**
  - Provide `/dev`, `/proc/self/{exe,maps,fd}`, `/proc/meminfo`, `/proc/cpuinfo`, and the minimal `/sys` that libdrm uses for device enumeration. Take the exact paths from the A8 open() list.
  - For bring-up, set `MESA_SHADER_CACHE_DISABLE=true`.
  - *Done when* libdrm enumerates the GPU node. This needs C6 first.
- **B5 Build the userland stack against musl.**
  - Cross-build on the workstation: zlib, expat, zstd (optional), libdrm, Vulkan-Loader, Mesa (Imagination Vulkan, **same commit as A6**, all other drivers disabled), Vulkan-Tools, and the A7 tests.
  - Install everything into the root XFS image, together with `libstdc++.so.6` and `libgcc_s.so.1` (B3a).
  - Use a meson cross file that names the toolchain's C and C++ compilers. Check Mesa's `meson.build` for its minimum C++ standard and GCC version.
  - The host needs Python + mako, meson and ninja. glslang and SPIRV-Tools, if the build needs them, are host-only tools.
  - *Done when* everything links and library resolution works on minikern.
- **B6 Go regression suite.** Do this first, before any other Track B/K change lands.
  - Automate an HIL check that everything working out of the box today still works:
    - The OpenRC port boots the system.
    - NanoG runs: edit, save and reopen a file.
    - qmcd, statsd and the other Go services come up.
    - Existing Go binaries run unchanged.
  - Run it after every Track B, K and C change, not only at the end.
  - *Done when* the suite runs green on HIL in one command and is wired into the Claude Code iteration loop.

---

## Track K: kernel infrastructure taken from BeOS (parallel with A/B, before C)

These three ideas from the BeOS/Haiku kernel directly help the GPU bring-up. Nothing here adds new syscalls or userland API yet.

- **K1 Named kernel objects.**
  - Every kernel object carries a name: thread, process, area, device, IRQ handler, and later GPU context/queue. Use a fixed 32-byte buffer, NUL-terminated, truncated if too long.
  - A global object registry assigns IDs so KDL (K3) can list everything.
  - Thread names:
    - The default is the exec basename.
    - Support `prctl(PR_SET_NAME/PR_GET_NAME)`.
    - Support writes to `/proc/self/task/<tid>/comm`, which musl's `pthread_setname_np` uses.
  - Kernel threads and areas get descriptive names at creation, e.g. `pvr_fw_heap`, `pvr_irq`, `nvme0_sq`.
  - *Done when* every live object appears with its name in KDL `threads` and `areas`, and `pthread_setname_np` from a musl program shows up there.
- **K2 Areas: the kernel memory-object abstraction.**
  - Model it on BeOS areas: a named, refcounted region with an owner (the kernel or a process).
  - Lock modes:
    - `NO_LOCK`: pageable. Swap exists, so this matters.
    - `FULL_LOCK`: wired.
    - `CONTIGUOUS`: wired and physically contiguous.
  - Cache attribute:
    - `cached`, with explicit clean/invalidate through the existing NVMe/Ethernet cache-maintenance path.
    - `uncached`, only if the hardware gives a way to do it. The U74 has no Svpbmt, so check how Linux handles uncached/DMA mappings on JH7110 before designing this.
  - Internal API:
    - `area_create(name, size, lock, cache)`, `area_delete`, refcount get/put
    - `area_phys()` / scatter-list access
    - `area_map_kernel()`, `area_map_user(proc, prot)`, used by BO mmap
    - `area_sync_for_device()` / `area_sync_for_cpu()` over a range
  - When a process exits, every area it owns is freed.
  - Users: the C0 DMA allocator, C3 GPU page tables, C4 firmware sections, C7 BOs. Don't migrate the working NVMe/Ethernet drivers now.
  - Not exposed to userland yet. Userland gets memory only through mmap and BOs.
  - *Done when* a stress test (10k create/map/delete cycles of mixed modes, plus a 4 MB contiguous allocation after deliberate fragmentation) shows zero leaks in KDL `areas`/`meminfo`, and killing a process frees its areas.
- **K3 KDL: kernel debugger on UART** (modelled on BeOS/Haiku "Kernel Debugging Land").
  - **Entry points:** kernel panic; an explicit `kdl_enter(reason)` from drivers (GPU hang, firmware assert, MMU fault); and a break-in sequence from the host over UART. Pick a sequence that never appears in normal output and make it configurable.
  - **SMP:** on entry, stop all other harts via SBI IPI and park them. `cont` resumes them, unless KDL was entered on a panic.
  - **Robustness:** polled UART I/O, no interrupts, no allocator. KDL uses only static buffers, so it works when the kernel is broken.
  - **Command registry:** `kdl_add_command(name, help, fn)`. Drivers register their own commands at init.
  - **Core commands:**
    - `help`, `threads`, `thread <id>` (state, registers, backtrace), `procs`, `areas`, `area <id>`
    - `mem <addr> <len>` for physical or virtual memory; `r`/`w` for MMIO, with `w` needing an explicit flag
    - `bt`, `irqs`, `timers`, `dmesg` (kernel log ring), `cont`, `reboot` (SBI reset)
  - **Backtraces:** build the kernel with frame pointers and embed the symbol table so `bt` prints symbol names.
  - **Machine-readable output:**
    - Each command's output starts with `KDL> <cmd>` and ends with `KDL_END rc=<n>`.
    - Each record is one line of `key=value` pairs.
  - **Host side:** add a tool in the repo, e.g. `tools/kdl` (Go), that attaches to the HIL UART, breaks in, runs commands and parses the output.
    - On a detected hang it automatically collects a standard dump (threads, dmesg tail, all `pvr_*` commands) **before** power-cycling.
  - **Hardening:** KDL exposes addresses and gives full control of the machine. Put it behind a build flag so hardened builds (KASLR thread) disable break-in and print only a panic summary.
  - **Reserved for Track C:** `pvr_regs`, `pvr_fwtrace`, `pvr_kccb`, `pvr_fwccb`, `pvr_mmu <gpu_va>`, `pvr_ctx`, `pvr_bo`.
  - *Done when* all of these work:
    - A forced panic lands at the KDL prompt with a symbolized backtrace.
    - Host break-in, `threads`, then `cont` resumes cleanly with the other harts restarted.
    - The host tool round-trips 100 scripted commands with parsed output and no lost lines.

---

## Track C: pvr kernel driver in minikern (needs A4, A8, B2, K2, K3)

Port from `drivers/gpu/drm/imagination/` and mirror its file layout where practical, so later upstream changes can be diffed in.

- **C0 Kernel infrastructure.** Audit what exists and add what's missing:
  - Char devices with ioctl, mmap, poll and release.
  - Per-open-file private state.
  - A DMA allocator for both contiguous and scattered memory, **built on K2 areas**. Don't create a second memory abstraction.
  - Cache maintenance for non-coherent DMA through `area_sync_*`. Treat the GPU as non-coherent until proven otherwise.
  - PLIC IRQ registration with a deferred handler (kthread/workqueue equivalent).
  - Delayed work, wait queues, refcounting and handle tables (idr/xarray-like).
- **C1 Platform glue.**
  - Turn on the power domain, enable clocks and deassert resets in the same order, with the same values, as Linux in A2.
  - *Done when* the core ID reads `36.50.54.182` and the register log matches Linux's up to this point.
- **C2 Device info.** Port the BVNC feature, quirk and enhancement tables and select the BXE-4-32 entry.
- **C3 GPU MMU and VM.** Port the page-table format (`pvr_mmu`) and the firmware VM context. The heap layout must match Linux exactly, including any A5 fixes.
- **C4 Firmware load and boot.**
  - Parse the firmware image and place its sections.
  - Configure the firmware processor (type from A5).
  - Build the FWIF init structures (`pvr_fw*`, `pvr_rogue_fwif*.h`).
  - *Done when* the firmware reaches READY and the FWIF init/config structures byte-diff identical to Linux, apart from addresses.
- **C5 Firmware plumbing.**
  - KCCB/FWCCB, the health check, and firmware trace output to UART.
  - Register the reserved `pvr_*` KDL commands (K3). A failed health check or a firmware assert calls `kdl_enter()`.
  - The power handshake (idle/off).
  - Hard reset and recovery. Do this **before** job submission, because hangs will happen.
- **C6 uAPI.**
  - Create `/dev/dri/card0` and `/dev/dri/renderD128`.
  - Implement only the DRM core ioctls that A8 shows in use: version, get_cap, gem_close, syncobj create/destroy/wait/reset/signal, and PRIME only if used.
  - Implement every `DRM_IOCTL_PVR_*` with identical struct layouts and errno behaviour.
  - Add a kernel-side ioctl trace toggle.
  - *Done when* `DEV_QUERY` output is byte-identical to Linux.
- **C7 Buffer objects.**
  - Create BOs, mmap offsets, VM map/unmap.
  - Handle the cacheability flags exactly as Linux does.
- **C8 Contexts and jobs.**
  - Create/destroy contexts, free lists and HWRT datasets.
  - `SUBMIT_JOBS` for transfer, compute, geometry and fragment.
  - Sync dependencies, and job timeout followed by reset.
- **C9 Faults.** Log GPU MMU faults with address and requester, and surface firmware asserts. In debug builds, enter KDL on the first fault.

**Gate C:** a musl test passes that does DEV_QUERY, creates and maps a BO, and pings the firmware through the KCCB.

---

## Track D: Mesa on minikern (needs B5, C8)

- **D1** `vulkaninfo` on minikern reports the same device and properties as Linux.
- **D2** Run the A7 ladder T1 → T7 in order. Each test must match the Linux checksum. On a mismatch, diff the ioctl sequence first (minikern ioctl trace vs the A8 strace) before changing anything else.
- **D3** Measure T7 blur time against Linux. If it is more than 10% slower, investigate cache maintenance and IRQ latency.
- **D4** Stability: loop T5 and T7 for 1 hour. Any hang triggers an automatic power-cycle and log capture. Target: zero unexplained hangs.
- **D5** Run the A9 dEQP-VK subset. The pass list must be at least as good as Linux's.

---

## Track E: presentation (separate, depends on display-controller work)

The GPU renders only into memory. HDMI output needs the JH7110 display controller driver, which is a separate project.

- **E1 Interim:** render offscreen, then either CPU-copy into the existing framebuffer (if HDMI fb exists) or dump the image over NetFS.
- **E2 Later:** KMS/display driver plus dma-buf sharing for direct scanout, then a Vulkan compositor, and GL apps via Zink.

## Backlog: BeOS-derived features (do NOT start before Gate D)

Listed so they aren't lost. Each one needs a design note approved by the human before any work starts.

- **Priority classes** instead of raw nice values: normal, display, urgent display, real-time media.
  - Unlike BeOS, add a mandatory per-process RT CPU budget. BeOS was single-user, so any app could starve the machine.
  - Uses: compositor and audio threads.
- **Node monitoring**, like BeOS `watch_node` (inotify-like). Needed by a Tracker-style file manager.
- **Ports with handle passing.** Only if RIO adopts a BLooper/BMessage-style API; that decision is still open. Otherwise use unix sockets with SCM_RIGHTS, which are already planned.
- **Areas exposed to userland** (create, clone, share by ID).
- **Rule for every extension syscall:** use a private high number range that can never collide with future Linux syscall numbers, and ship two equivalent wrappers: a small C library on top of musl and a Go package. Never reuse Linux numbers.
- **Not planned:** BFS-style live queries inside the kernel. If wanted, build a userland indexer over XFS xattrs plus node monitoring. Loadable driver add-ons are also not planned.

## Out of scope

- A native OpenGL ES driver. The open stack has none, so GL goes through Zink later.
- Video decode.
- The display controller driver.
- GPU DVFS and power tuning.
