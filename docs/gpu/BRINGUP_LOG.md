# GPU bring-up log

Every attempt in the PowerVR BXE-4-32 bring-up is logged here: what was tried, on which versions
(`versions.md`), what happened, and the evidence (paths under `refs/`, UART logs, dmesg). Newest entries
at the bottom. Each entry has an anchor so `docs/plan/devplan.csv` can point at it as `evidence`
(e.g. `docs/gpu/BRINGUP_LOG.md#2026-12-18-a1-1`).

Status lives in the CSV only; this file is the narrative and the record.

Entry template:

```
## <YYYY-MM-DD> <plan id(s)> — <short title>   {#<yyyy-mm-dd>-<id>}

- **Goal:** what this attempt was meant to show
- **Setup:** kernel / Mesa / firmware / toolchain (versions.md section), board state, boot path
- **Did:** commands, patches, parameters
- **Saw:** output, with the decisive lines quoted
- **Evidence:** paths
- **Next:** what follows, or what blocks
```

---

## 2026-12-17 P1 — repository created   {#2026-12-17-p1}

- **Did:** RIO seeded from `$MONOREPO`: minikern (`kernel/`), QuokkaOS (`userland/quokkaos`), board
  tools (`tools/netfs`, `tools/boardfs`, `tools/qmc`), shared Go libraries (`lib/go/`), musl and
  compiler-rt (`third_party/c/`); `tools/planview` and this plan added. Built artifacts of the
  workstation's `~/vf2` copied to `prebuilt/vf2-119/` (gitignored).
- **Next:** track A (Linux oracle) and B6 (Go regression suite) are the first Ready items.

## 2026-12-18 A1.1, A2.1, A2.2, A3.1, A4.1, A6.1 — choosing the oracle's pieces   {#2026-12-18-a1-1}

- **Goal:** pin the kernel, Mesa and firmware for the Linux oracle, and find out what the JH7110 GPU needs
  from the platform and what already exists upstream.
- **Did:** desk research from live sources (kernel.org, git.kernel.org, gitlab.freedesktop.org, StarFive's
  downstream kernel, the Imagination firmware issues, domibel's bring-up). Every fact has a URL in
  `docs/gpu/research/2026-12-18-track-a.md`. The deciding facts were re-checked directly: `releases.json`
  (7.3.9 is stable), `git ls-remote` of `v7.3.9`, `mesa-26.3.2` and the firmware branch, and the firmware
  blob's sha256 after fetching it.
- **Saw:**
  - **A1.1 kernel: Linux 7.3.9** (`d88db0af`). Reasons are in `versions.md`.
  - **A2.1:** mainline (7.3.9 and linux-next `next-20261217`) has **no GPU node** in `jh7110.dtsi`, and
    `img,powervr-rogue.yaml` has no StarFive or `img-bxe-4-32` compatible. No JH7110 GPU patch is on any
    list (searched through patchwork; lore blocks automated access).
    The only node is out of tree: domibel `f4426d014faa`, with
    `"starfive,jh7110-gpu", "img,img-bxe-4-32", "img,img-rogue"` and `dma-noncoherent`. Its six
    clock-names would fail the current binding's three-clock limit.
  - **A2.2:** the GPU at `0x1800_0000`, PLIC 82, PD GPUA (2), resets 21 and 22, six syscrg clocks
    (45–50), 594 MHz, and a ten-step power-up order. All are written up in `docs/gpu/jh7110-gpu-hw.md`.
  - **A3.1:** see the next entry.
  - **A4.1:** firmware `rogue_36.50.54.182_v1.fw` at `8a58f818` (1.1.OS@6976702), sha256 `59127d3a…`.
    It is fetched into `firmware/` by `tools/firmware/fetch_powervr.sh` and never committed. Its ELF
    header says **MIPS** (machine 8), entry `0xbfc00001`: evidence for A5.1, not yet compared with the
    driver's choice.
  - **A6.1: Mesa 26.3.2** (`959338a3`). It has `bxe-4-32.h` and selects the device by driver name
    `powervr` (no compatible list), but needs `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1`.
  - **Prior art: the GPU works under Linux on a VF2 already** (linux-firmware issue #3;
    github.com/domibel/visionfive2_gpu_bringup).
    - Setup: v7.3-rc5 plus about 12 patches (extra clocks and the `doma` reset, a `RGX_CR_POWER_EVENT`
      rascal/dust power-up with partly guessed bitfields, the support-check bypass, SiFive L2 cache
      maintenance, refcount and MMU fixes). The working config includes
      `RISCV_NONSTANDARD_CACHE_OPS` and CMA.
    - Result: Vulkan 1.2 and GL 3.2 through Zink; vkmark 1080p cube 159 fps.
    - Imagination traced the last blocker to missing cache maintenance on this non-coherent SoC.
- **Evidence:** `docs/gpu/versions.md`, `docs/gpu/jh7110-gpu-hw.md`, `docs/gpu/research/2026-12-18-track-a.md`.
- **Next:**
  - A1.2: build 7.3.9 with the config above plus the cache-maintenance option.
  - A2.3: check each clock, reset and domain against mainline drivers.
  - A2.4: write the node, starting from domibel's and fitting the binding.
  - A3.2: `exp_hw_support=1` (no local patch needed for the gate itself).
  - Licensing: domibel's kernel patches are patches to Linux (GPL, or dual GPL/MIT inside
    `drivers/gpu/drm/imagination`). They may be applied to the **Linux oracle** and kept as
    `patches/linux/*.patch`, but **nothing from them is copied into minikern** unless the file's SPDX
    offers MIT (ground rule 2).

## 2026-12-18 A3.1 — how 7.3.9 gates this GPU   {#2026-12-18-a3-1}

- **Mechanism (both exist):** `pvr_device.c` (7.3.9, lines 511–611) has a hard-coded support table
  (`pvr_gpu_support_level`). It lists only 33.15.11.3, 36.52.104.182 and 36.53.104.796 as SUPPORTED, so
  everything else is UNKNOWN. The table is bypassed by the module parameter
  **`exp_hw_support`** (bool, perm 0600), added in commit `1c21f240fbc1`, first in v7.0-rc1.
  - **36.50.54.182 is UNKNOWN**, so without the parameter probe fails with
    `"Unknown GPU! Set 'exp_hw_support' to bypass this check."` and `-ENODEV`. With it, the driver
    warns "Running on unknown hardware; expect issues."
  - A separate `gpuid` parameter (charp, 0400) overrides the BVNC read from the hardware. It is not
    needed here.
- **The May 2026 revert did not land:** Geert Uytterhoeven's revert (2026-05-11) was objected to by
  Imagination the same day. The parameter is still in 7.3.9, 7.4-rc7 and linux-next.
- **Path for A3.2:** boot with `powervr.exp_hw_support=1`. No local patch is needed for the gate.
- **Evidence:** `docs/gpu/research/2026-12-18-track-a.md` §A3.1 (code quoted with the URL).

## 2026-12-18 K2.2 — DMA coherency and uncached memory on the JH7110   {#2026-12-18-k2-2}

- **Saw:**
  - Mainline treats all JH7110 devices as coherent and has no truly uncached mapping without Svpbmt.
  - The GPU (with display, codecs, ISP) is on the non-snooping system port.
  - The only S-mode cache maintenance is the L2 Flush64, which writes back and invalidates.
  - The TRM lists an **uncached DRAM alias at PA + `0x4_0000_0000`**, which StarFive's 5.15 kernel used.
- **Evidence:** `docs/kernel/areas.md` §1, `docs/kernel/research/2026-12-18-dma-coherency.md`.
- **Next:** K2.1 design note on these facts. K2.3 measures the alias on the board before relying on it.

## 2026-12-18 A1.3 — the NVMe repartitioned for the Linux oracle   {#2026-12-18-a1-3-nvme}

- **Goal:** room for the oracle's rootfs on the board's NVMe without losing minikern's root. Approved by
  Matt: ROOT 64 GiB / Linux ~54 GiB. Runbook: `docs/gpu/oracle-disk.md`.
- **Setup:**
  - The RAM-only oracle: Linux 7.3.9 (`1381c006…`, with NVMe/PCIe, STG clocks, network and XFS built
    in) plus the Alpine initramfs, netbooted by `tools/linux/boot_linux.py`.
  - Everything over SSH with its own pinned host key.
- **Did and saw, one checked step after another:**
  1. **Layout as expected:**
     - `p1` vfat `BOOT` 512 MiB;
     - `p2` xfs `ROOT` with UUID `a1b5eeac…`, 168 MB used;
     - old `sfdisk -d` and `xfs_info` saved.
  2. **Backup, with both partitions mounted read-only.**
     - On the board: sha256 manifests (ROOT 85 files, 44 directories, 95 links; BOOT 41 files) and GNU
       `tar --xattrs --acls --numeric-owner` streamed to the laptop.
     - On the laptop: every file unpacked and matched its sha256, and the counts were identical.
     - A second copy is on the workstation, with identical sha256 (`prebuilt/backups/…`,
       `.119:~/vf2/backups/…`).
  3. **New GPT:**
     - `p1` byte-identical;
     - `p2` at the same start, 134,217,728 sectors (64 GiB), type and GUID kept;
     - `p3` `LINUX` from sector 135,268,352 (aligned), 114,800,640 sectors (54.7 GiB).
     - Read back with `sfdisk -d`.
  4. **New ROOT:** `mkfs.xfs -L ROOT` with every feature flag explicit and equal to the old `xfs_info`
     (crc, finobt, sparse, rmapbt, reflink, bigtime, inobtcount, nrext64 on; exchange, metadir, parent
     off; 4 KiB sectors, 512 B inodes, 16384-block log). The feature diff old → new is empty.
  5. **Restore:**
     - `tar --compare` reports no differences (contents, modes, owners, mtimes, link targets);
     - all 85 sha256 match;
     - the counts are identical.
     - The POSIX-ACL messages during extract were harmless: the RAM kernel lacks XFS ACL support, and the
       source had no ACLs.
  6. **`p3`:** `mkfs.ext4 -L LINUX`. Everything unmounted.
  7. **Back on minikern:**
     - `./gen_goregress.sh` power-cycled the board: **39/39 pass**
       (`.cache/goregress/20261218T140016Z.json`).
     - `/proc/volumes`: ROOT 64 GiB with the new UUID, mounted read-write after `xfs_repair=check`;
       `p3` `unknown` and left alone; 225 MB used as before.
- **Evidence:**
  - `prebuilt/backups/2026-12-18-nvme-before-repartition/`, local: before/after `sfdisk`, `xfs_info`,
    `blkid`, manifests, counts, tars;
  - this entry.
- **Next:** the Debian riscv64 glibc rootfs on `p3` (A1.3 proper), then A1.4: one host command boots
  either kernel.

## 2026-12-18 A1.3 — the Debian rootfs on LINUX, and a TRNG probe that stops a CPU   {#2026-12-18-a1-3-trng}

- **Goal:** a glibc Linux root for the oracle, built by a script, on `p3` (`LABEL=LINUX`), with minikern's
  ROOT never touched; then a disk boot that comes up every time.
- **Setup:**
  - The Linux 7.3.9 oracle (`Image` `1381c006…`, unchanged by the GPU patches: powervr is a module).
  - The RAM oracle as the builder.
  - `tools/linux/rootfs-debian.sh`, run on the board: debootstrap trixie riscv64 natively, the Release
    signature checked against debian-archive-keyring. It refuses any device not labelled LINUX.
  - `tools/linux/install_payload.sh` copies in the 7.3.9 modules and the PowerVR firmware, re-checked
    against its pinned sha256 (`59127d3a…`).
- **Did and saw:**
  1. **Two fixes before the rootfs built.**
     - BusyBox's wget has no timeout, and one stalled mirror connection hung debootstrap until it gave up on
       a package. The script now uses GNU wget, with a 30 s read timeout and retries.
     - debootstrap does not resolve `A | B` dependencies, so `systemd-resolved` (needing
       `default-dbus-system-bus | dbus-system-bus`) stayed unconfigured. `dbus` is now named.
     - Both runs were restarted from an empty partition, so the script is proven from scratch.
     - Result: 250 packages, 1.0 GB, `dpkg --audit` clean.
  2. **The script never unmounted** its bind mounts of `/proc`, `/sys` and `/dev`. A later `rm -rf` of the
     target would have reached the RAM system's live `/dev`. An exit trap now detaches them; verified 0 left.
  3. **The disk root boots.** ext4 is mounted read-write at 2.4 s, systemd 257 starts, and the
     `rio-oracle-ready` unit prints `rio-oracle: ready 7.3.9`.
     - The disk's own SSH host key was read from the partition over the pinned RAM oracle, never by trust on
       first use: `SHA256:BtV0HEZgzlpvdL74dsPcOu4oPqj7vIFKwBGK7ooMCWI`, in
       `.cache/linux-oracle/known_hosts_disk`.
  4. **No network at first.** udev renames the GMACs to `end0`/`end1`, and the `.network` matched only
     `eth*`. It now matches `end*` as well, and identifies to DHCP by MAC, so the board keeps `.20`.
  5. **The hang.** 3 of 7 disk boots stopped at about 6–15 s, during module autoload:
     - `rcu_sched detected stalls`, with CPU 0 answering no IPI.
     - The last driver line differed between boots (QSPI `spl` partition, PL022), so the first guess was the
       QSPI NOR. That module was refused, and the next boot still hung.
     - `initcall_debug ignore_loglevel` named the culprit. On CPU 0, `starfive_trng_driver_init
       [jh7110_trng]` is called at 15.609 s and is the one init call that never returns; every call around it
       returns.
  6. **The guard.** `/etc/modprobe.d/rio-oracle-guards.conf` refuses `jh7110_trng` (`blacklist` and
     `install /bin/false`). The kernel seeds from jitter entropy without it.
     - The QSPI refusal is kept for its own reason: that flash holds SPL and U-Boot, and the oracle has no
       business with it.
     - Afterwards: **6 of 6 disk boots clean**, each checked over pinned SSH, with `jh7110_trng` and
       `spi_cadence_quadspi` not loaded. At the earlier 3-in-7 rate, six clean boots in a row would happen by
       chance about 3 % of the time.
     - SPL and U-Boot still boot from the flash after the hangs.
  7. **"degraded".** `systemd-networkd-wait-online` waited for both GMACs, while only one has a cable, and
     failed after 2 minutes on every boot. It now waits for any link (`--any --timeout=60`); after that,
     `systemctl is-system-running` reads `running`.
- **Evidence:**
  - `refs/linux-oracle/boot/2026-12-18-trng-hang-initcall-debug.txt`: the hang, with initcall_debug.
  - `tools/linux/rootfs-debian.sh`, `tools/linux/install_payload.sh`, `tools/linux/boot_linux.py --root`.
  - This entry.
- **Not pursued:** why the JH7110 TRNG probe stops a hart under 7.3.9. Off-plan: the oracle does not need
  it, and debugging it is debugging Linux, not the GPU (§1, one unknown at a time). Recorded here for
  anyone who does.
- **Next:** A1.4, one host command (`tools/linux/boot_board.sh`) and three alternating cycles. The GPU dtb
  is staged beside the plain one as `…-v1.3b-gpu.dtb`, for A3.2.

## 2026-12-18 A1.4 — one command, either kernel   {#2026-12-18-a1-4}

- **Goal:** one host command boots either kernel, and three alternating cycles succeed with no hand on
  the board.
- **Setup:** `tools/linux/boot_board.sh minikern|linux|linux-ram`. Nothing on the board changes to
  switch kernels:
  - `minikern` is a relay power cycle (the saved `bootcmd`), proven by the full Go gate (`gen_goregress.sh`);
  - `linux` stops autoboot and netboots the oracle onto the LINUX root for that one boot, proven by the ready
    line and then SSH with the disk's pinned key;
  - `linux-ram` is the same with the RAM initramfs, touching no disk.
- **Saw:** linux, minikern, three times over:
  - every Linux boot ready in 51–53 s from power-on, `systemctl is-system-running` = `running`, 16 s of
    uptime at the check, 0 RCU stalls;
  - every minikern boot passed the gate 39/39, in 46–49 s.
  - The 16 s, against 131 s before, is the any-link wait (`#2026-12-18-a1-3-trng`, step 7).
- **Evidence:** `refs/linux-oracle/boot/2026-12-18-a1-4-alternating.txt`.
- **Next:** A1.5, the smoke test (shell, SSH through the bridge, `/sys/class/drm`).
- **The gate's power cycle, settled the same day.**
  - After minikern powers itself off through SBI (`minikern.halt=poweroff`), the gate's 4 s off time left
    the board silent at power-on, **2 times out of 2**.
  - An 8 s cycle by hand brought it back both times.
  - `tools/goregress/internal/adapters/bridge` now keeps the power off for **10 s**. In the control run
    (software power-off, then the gate) it came back and passed 39/39.
  - From a running board, 4 s had always worked. The difference is the state a self-powered-off board is
    left in.

## 2026-12-18 A3.2 — powervr accepts the BXE-4-32; its firmware does not boot   {#2026-12-18-a3-2}

- **Goal:** the driver no longer refuses this core.
- **Setup:**
  - Linux 7.3.9 with `patches/linux/7.3.9/0001–0003`.
  - The GPU dtb `jh7110-starfive-visionfive-2-v1.3b-gpu.dtb` (`c68690ed…`), staged beside the plain one and
    used only when asked for (`boot_linux.py --dtb …-gpu.dtb --root …`).
  - The Debian root, with `options powervr exp_hw_support=1`, and `rogue_36.50.54.182_v1.fw` (`59127d3a…`).
- **Safety check first:** 7.3.9's powervr asks for no regulator, OPP or devfreq. The node's
  `power-domains` is the SoC's own PMU (`JH7110_PD_GPUA`), not the AXP15060 PMIC, whose voltages stay
  untouched.
- **Saw:**
  - No patch was needed beyond A3.1's finding: the module parameter is the mechanism, and it reads `Y`.
  - `powervr 18000000.gpu: [drm] Running on unknown hardware; expect issues.` The core is accepted.
  - `loaded firmware powervr/rogue_36.50.54.182_v1.fw`, then `FW version v1.1 (build 6976702 OS)`.
  - Then, 5.0 s later: `*ERROR* Firmware failed to boot` and `probe … failed with error -110`. No DRM card.
  - The system stayed up: no stall, SSH fine. The PMU's `sync_state() pending due to 18000000.gpu` follows
    from the failed probe.
- **Evidence:** `refs/linux-oracle/boot/2026-12-18-a3-2-powervr-probe.txt`.
- **Next:** the firmware boot failure is A4/A5's subject: firmware processor type (MIPS, A5.1), heap
  shift (A5.2: BXM-4-64 needed `ROGUE_FW_HEAP_MIPS_SHIFT` 24 → 25), register dump on failure (A5.3), and
  the firmware trace (A5.4).

## 2026-12-18 A5 — the firmware boots once the CPU can write uncached memory   {#2026-12-18-a5-xpbmtuc}

- **Goal:** find why the firmware loads and then times out (`Firmware failed to boot`, `-110`,
  `#2026-12-18-a3-2`).
- **Reasoning, from our own record, before any change:**
  - The firmware processor is right. It is MIPS: the image is ELF32 `e_machine` 8. For unknown
    hardware, 7.3.9 takes the feature set from the firmware's own header (`pvr_device.c:686`), so the
    MIPS path is the one selected.
  - 7.3.9's powervr maps firmware memory `pgprot_writecombine` and syncs only CPU-cached objects. On the
    U74, with no Svpbmt, that mapping is **cached**. K2.2's research had already concluded that "mainline
    cannot produce truly uncached memory on JH7110". A non-coherent GPU then never sees what the CPU
    wrote, and the boot handshake never completes.
  - domibel's working kernel names `CONFIG_ERRATA_SIFIVE_XPBMTUC`. That is Bo Gan's RFC v2 (2026-03),
    which makes PTE bit 32 select the JH7110's uncached DRAM alias, PA + 0x4_0000_0000.
  - The research note's "two-line `sifive_ccache.c` patch" (`7240d995571a`) was **wrong**. That commit is
    driver-side syncs, an earlier workaround for the same problem, and is no longer on his 7.3 branch.
    Corrected in the note and in `jh7110-gpu-hw.md`, where this becomes gap 9.
- **Did:**
  - `patches/linux/7.3.9/0004–0007`: Samuel Holland's `ALTERNATIVE_3` and Bo Gan's three patches, taken
    from domibel's `jh7110_dc8200_hdmi_v7.3-rc5`.
    - The first three are verbatim.
    - The last is rebased onto 7.3.9, whose SiFive `MAL_9092` erratum 7.3-rc5 lacked; its `[RIO: …]` line
      says exactly what moved.
    - All seven apply to pristine 7.3.9 with the build's own `patch -p1 --forward`.
  - `CONFIG_ERRATA_SIFIVE_XPBMTUC=y` added to `tools/linux/oracle.config`; the build checks it took effect.
  - New oracle `Image` `7037658c…`, staged on `.119`, with the old one kept as `Image.prev-20261218-noxp`.
    Matching modules were installed on the disk root.
- **Saw:**
  - `Using XPbmtUC bit 32` at boot. The RAM oracle and the disk root both boot as before.
  - With the GPU dtb: `Running on unknown hardware`, `loaded firmware …`, `FW version v1.1 (build 6976702
    OS)`, then **`[drm] Initialized powervr 1.0.0 for 18000000.gpu on minor 0`**. `/dev/dri/card0` and
    `renderD128` exist, and the GPUA domain is on with the GPU `active`.
  - **Control:** the same firmware, dtb, disk root and kernel version without the erratum gives
    `-110`. The one difference is uncached memory.
- **Evidence:** `refs/linux-oracle/fw-boot/2026-12-18-xpbmtuc-firmware-boots.txt`.
- **Next:** A4.3's ten idle minutes, then A5.4's firmware trace, and the first GPU work on Linux (A6/A7).
  minikern will need the same thing, its own uncached mapping of that alias (K2), before C4 boots this
  firmware.

## 2026-12-18 A6.2–A6.5 — the Linux Vulkan stack sees the BXE-4-32   {#2026-12-18-a6}

- **Goal:** Mesa's Imagination Vulkan driver on the oracle, and `vulkaninfo` listing the GPU.
- **Setup:**
  - The disk oracle: 7.3.9 with `0001–0007`, the GPU dtb, and firmware `8a58f818`.
  - The userland, built natively on the board by `tools/linux/build_oracle_userland.sh` from pinned,
    hash- and signature-checked sources: libdrm 2.4.134, Vulkan-Headers/Loader/Tools v1.4.341, and
    **Mesa 26.3.2** (`-Dvulkan-drivers=imagination`, no GL, no gallium, no window systems).
- **Found on the way:** Mesa 26.3 refuses `-Dllvm=disabled` ("CLC requires LLVM"). The pvr driver's
  internal kernels are OpenCL C, compiled by `mesa_clc` at build time, which needs LLVM 19, Clang, libclc
  and the SPIR-V translator (Debian's, on the board). The shader compiler itself stays NIR-based. The
  same requirement lands on the musl cross build: B5.4 is blocked on those host packages (root).
- **Device selection (A6.4), read in the source:**
  1. `pvr_instance.c` enumerates DRM devices with `drmGetDevices2`.
  2. It keeps **platform-bus** devices.
  3. It picks the render node whose DRM driver name is `powervr`; the winsys is chosen by that same name
     (`pvr_winsys.c`).
  - There is no compatible-string list, so the JH7110 needs **no Mesa patch**.
- **Saw (A6.5):** `vulkaninfo --summary` with `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1`:
  - **`PowerVR B-Series BXE-4-32 MC1`**, vendorID `0x1010`, deviceID **`0x36054182`** (the BVNC), an
    integrated GPU;
  - API 1.2.363, `Imagination open-source Mesa driver`, Mesa 26.3.2.
  - Mesa's only warning: "Core count fetching is unimplemented. Setting 1 for now", which is right for this
    MC1 core.
- **Evidence:** `refs/linux-oracle/vulkaninfo.txt`, `refs/linux-oracle/2026-12-18-a6-2-userland.txt`.
- **Next:** A7.11, the test ladder T1–T7 on Linux, for the golden results minikern must later match.

## 2026-12-18 A7.11 — the ladder passes on the BXE-4-32 under Linux   {#2026-12-18-a7-11}

- **Goal:** T1–T7 on the real GPU under the Linux oracle; the golden results minikern must later match.
- **Setup:**
  - The disk oracle with 7.3.9 and `0001–0008`, the GPU dtb, Mesa 26.3.2.
  - `tools/linux/run_ladder_oracle.sh` builds `tests/gpu` natively on the board. The SPIR-V headers come
    from Bazel on the laptop; the flags are those of the BUILD files.
- **First run (0001–0007):** T1 and T2 passed, and T2's checksum matched the laptop's. **T3–T7 failed**: wrong
  data, and the firmware reported each compute job as `Reset reason=1 (Guilty lockup)`, `Data Master=4
  (Compute)`. Everything that needs the shader units failed; only CPU-visible memory worked. This was gap 6
  of `jh7110-gpu-hw.md`: this BVNC's Rascal/Dust must be powered through `RGX_CR_POWER_EVENT` before they
  leave reset.
- **Did:** carried Icenowy Zheng's `f781bde6ec60` verbatim as `0008`. It is GPU-internal and BVNC-gated,
  with a bounded wait; the PMIC is untouched. The `Image` is unchanged (`7037658c…`), because only
  `powervr.ko` changes. Nothing else changed, to keep one unknown at a time.
- **Saw:** **7 of 7 pass**, with no reset in dmesg.

  | Test | Checksum | ms | Against the laptop (Intel UHD 620, lavapipe) |
  |---|---|---|---|
  | T1 | `0000000036054182` | 975 | the device id |
  | T2 | `83bdc73b0ede5e32` | 154 | identical on both |
  | T3 | `8ce019fcad97fb25` | 52 | identical on both |
  | T4 | `5f9454df3b19197f` | 599 | identical on both |
  | T5 | `8071cffc0b3face9` | 332 | equals lavapipe's |
  | T6 | `f54dcb2a82de0321` | 335 | equals Intel's |
  | T7 | `32ff0065ebf2dbd6` | 410 | identical on both, bit-exact with the CPU reference |

- **Evidence:** `refs/linux-oracle/ladder/2026-12-18-ladder-rascaldust.json` (golden), and
  `…/2026-12-18-ladder-before-rascaldust.json` (the failing run).
- **Next:** the A8 traces (strace, ioctls, register writes); among them, what the `GUESS_*` power-event
  fields actually do (A8.4). minikern's driver will replay the measured sequence.
