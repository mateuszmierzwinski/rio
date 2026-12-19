# JH7110 GPU — the hardware description (plan A2.2, A2.3, A5.1)

What the PowerVR BXE-4-32 MC1 (BVNC `36.50.54.182`) on the JH7110 needs from the platform: registers,
interrupt, clocks and rates, resets, power domain, and the order in which they are brought up.

**Sources.**
- **Primary:** StarFive's downstream kernel, branch `JH7110_VisionFive2_6.6.y_devel` @
  `c09d91536baa616af1538a5bd2dbdf95c6e107d8`. Its `6.12.y_devel` @ `4cecf169` is identical here.
  Read for platform glue only, never for its firmware interface (`GPU_BRINGUP_TASKS.md` §2).
- **Cross-checked against:** the live device tree dumped from a board on which mainline-based Linux
  drives this GPU (domibel, `visionfive2-live.dts`), and mainline v7.3.9's clock driver and binding
  headers.
- The full research notes, with a URL for every fact, are in
  `docs/gpu/research/2026-12-18-track-a.md`.

## Summary

| Item | Value | Source |
|---|---|---|
| Register window | `0x1800_0000`, size `0x10_0000` (1 MiB) | downstream `jh7110.dtsi` L1388; `sf_7110/sysconfig.h` `STARFIVE_7110_GPU_PBASE` |
| Second `reg` window | `0x0130_C000`, size `0x1_0000`. Purpose undocumented; the downstream glue never maps it | downstream `jh7110.dtsi` |
| Interrupt | PLIC source **82** | downstream DT `interrupts = <82>`; `sysconfig.h` `STARFIVE_7110_IRQ_GPU 82 //77 + 5` |
| Power domain | `pwrc` (`0x1703_0000`) domain **`JH7110_PD_GPUA` = 2** | downstream DT; `dt-bindings/power/starfive,jh7110-pmu.h` |
| Resets (syscrg) | `rst_apb` = `JH7110_SYSRST_GPU_APB` **21**; `rst_doma` = `JH7110_SYSRST_GPU_DOMA` **22** | downstream DT; live DT `0x15`, `0x16` |
| DMA | **non-coherent**: the GPU sits on the system port and does not snoop the CPU caches | downstream glue uses `sifive_l2_flush64_range`; domibel's node adds `dma-noncoherent`; `docs/kernel/research/2026-12-18-dma-coherency.md` |
| Firmware processor | **MIPS** (the firmware image is ELF32, little-endian, `e_machine` = 8), entry `0xbfc00001` | read from `rogue_36.50.54.182_v1.fw` (2026-12-18). **Confirmed on the board** the same day: 7.3.9 takes the feature set of unknown hardware from the firmware header, so it drives the MIPS path, and the firmware boots (`BRINGUP_LOG.md#2026-12-18-a5-xpbmtuc`) |

### Clocks (syscrg `0x1302_0000`)

| Downstream name | Mainline-style name (domibel) | Macro | Index | Type, parent (mainline `clk-starfive-jh7110-sys.c` v7.3.9) |
|---|---|---|---|---|
| `clk_bv` | `core` | `JH7110_SYSCLK_GPU_CORE` | 45 | divider (max 7) of `gpu_root` (3), a mux of PLL2_OUT / PLL1_OUT |
| `clk_core` | `core_clk` | `JH7110_SYSCLK_GPU_CORE_CLK` | 46 | gate, parent GPU_CORE |
| `clk_sys` | `sys` | `JH7110_SYSCLK_GPU_SYS_CLK` | 47 | gate, parent ISP_AXI |
| `clk_apb` | `apb` | `JH7110_SYSCLK_GPU_APB` | 48 | gate, parent APB_BUS |
| `clk_rtc` | `rtc` | `JH7110_SYSCLK_GPU_RTC_TOGGLE` | 49 | gated divider (max 12), parent OSC |
| `clk_axi` | `mem` | `JH7110_SYSCLK_NOC_BUS_GPU_AXI` | 50 | gate, parent GPU_CORE |

The live DT of the working board lists exactly these six (`0x2d 0x2f 0x32 0x2e 0x30 0x31`).

### Rates

- **GPU_CORE: 594 MHz**, or **396 MHz** when the device tree has `/opp-table-0/opp-1250000000` (a bin-2
  part). Downstream `sysconfig.h` `RGX_STARFIVE_7100_CORE_CLOCK_SPEED`, set by `clk_set_rate` on
  `clk_bv`.
- The device tree sets no rate (`assigned-clock-rates` absent).
- Datasheet: "up to 600 MHz (400 MHz by default)"
  (https://doc-en.rvspace.org/JH7110/Datasheet/JH7110_DS/gpu.html).
- Our board's own value is read in A2.3/C1.2 and recorded here.

## Power-up order (downstream `sf_7110/sysconfig.c`)

1. Power domain **GPUA** on (runtime PM through genpd, `pwrc`).
2. PMU hardware-event mask cleared: `starfive_pmu_hw_event_turn_off_mask(0)`.
3. Enable **`clk_axi`** (`NOC_BUS_GPU_AXI`, 50). Never disabled on suspend.
4. Enable **`clk_apb`** (48).
5. Enable **`clk_rtc`** (49).
6. Set **GPU_CORE** (45) to 594 MHz (or 396 MHz).
7. Enable **`clk_core`** (46).
8. Enable **`clk_sys`** (47).
9. Deassert **`rst_apb`** (21).
10. Deassert **`rst_doma`** (22).

Power-down (`u0_img_gpu_disable`) asserts both resets, disables apb, rtc, core and sys (not axi), then
masks the PMU events again.

### What mainline v7.3.9 does instead

`pvr_power.c` does the following:
- enables only `core`, `sys` and `mem` (max 3 clocks in `img,powervr-rogue.yaml`);
- waits 1 µs, then deasserts a **single** reset;
- attaches power domains with `dev_pm_domain_attach_list`.

A JH7110 GPU therefore also needs `apb`, `rtc`, `core_clk` and the second (`doma`) reset. That is what
domibel's out-of-tree commit `3833066ecdf4` adds; A2.4 and A10.1 take it up. Mainline has no GPU node for
the JH7110 at all (A2.1).

## Beyond the platform glue

Found in the working out-of-tree bring-up (domibel, VF2 v1.3B). Recorded here because each one is a
hardware fact minikern's driver (track C) will meet:

- **Rascal and dust power-up.** Before Rascal/Dust leave soft reset, they are powered through
  `RGX_CR_POWER_EVENT` (`0x0038`) for this BVNC only (commit `f781bde6ec60`, with Icenowy Zheng). Some
  bitfields there are named `GUESS_*`: reverse-engineered, not documented.
- **Cache maintenance is required.** Without it, "the FW handshake never completes". The cited commit
  `7240d995571a` is explicit driver-side syncs; on 7.3 the working kernel gets there with uncached
  memory instead (gap 9). Imagination traced fragment-job hangs to missing cache maintenance
  in `pvr_queue_signal_done_fences` and `pvr_kccb_wait_for_completion` (issue #3, 2026-09-23).
- **The firmware heap shift is unchanged.** The firmware at `8a58f818` boots with mainline's
  `ROGUE_FW_HEAP_MIPS_SHIFT 24`: **measured on our board 2026-12-18** (A5.2), unpatched 7.3.9 value. The 24 → 25 change in issue #2 was for an older BXM-4-64 image, not
  this core.

## Gaps against mainline 7.3.9 (plan A2.3)

Checked 2026-12-18 by reading the 7.3.9 source (signed tarball, `tools/linux/build_linux.sh`):
`drivers/clk/starfive/clk-starfive-jh7110-sys.c`, `include/dt-bindings/{clock,reset,power}/starfive,jh7110-*.h`,
`drivers/pmdomain/starfive/jh71xx-pmu.c`, `arch/riscv/boot/dts/starfive/jh7110*.dtsi`, and
`drivers/gpu/drm/imagination/pvr_power.c`, `pvr_device.c` and the binding.

### What mainline already has

| Item | In 7.3.9 | Notes |
|---|---|---|
| `GPU_ROOT` (3) | `JH71X0__MUX(…, "gpu_root", 0, 2, PLL2_OUT, PLL1_OUT)` | **not** in any `assigned-clocks`, so its parent is whatever the firmware left |
| `GPU_CORE` (45) | `JH71X0__DIV(…, "gpu_core", 7, GPU_ROOT)` | settable divider 1–7, so 594 MHz = PLL2 1188 MHz / 2 |
| `GPU_CORE_CLK` (46) | gate, parent GPU_CORE | matches downstream |
| `GPU_SYS_CLK` (47) | gate, parent ISP_AXI | matches |
| `GPU_APB` (48) | gate, parent APB_BUS | matches |
| `GPU_RTC_TOGGLE` (49) | gated divider (max 12), parent OSC | matches |
| `NOC_BUS_GPU_AXI` (50) | gate, parent GPU_CORE | matches |
| Resets 21 (`GPU_APB`), 22 (`GPU_DOMA`) | in the binding; the JH7110 reset driver handles any index of the syscrg reset registers | `NOC_BUS_GPU_AXI` reset (27) also exists; downstream never touches it |
| Power domain `JH7110_PD_GPUA` | `jh71xx-pmu.c`: name "GPUA", bit 2 | switched through `SW_TURN_ON_POWER` (`0x0C`) and the `SW_ENCOURAGE` (`0x44`) sequence |
| L2 maintenance for non-coherent DMA | `sifive_ccache.c` marks `starfive,jh7110-ccache` with `QUIRK_NONSTANDARD_CACHE_OPS` | registered **only** with `CONFIG_RISCV_NONSTANDARD_CACHE_OPS`, which on a JH7110 config only `STARFIVE_STARLINK_CACHE` selects. `tools/linux/oracle.config` enables it, with the reason |

### The gaps, and the plan for each

1. **The pvr driver knows three clocks and one reset.** `pvr_power.c` enables `core`, `sys` and `mem`,
   then deasserts a single reset. `apb`, `rtc` and `core_clk` would stay off (or be switched off as
   unused), and the `doma` reset would stay asserted.
   **Plan:** carry domibel's `3833066ecdf4` (optional `apb`/`core_clk`/`rtc` clocks, a secondary
   `doma` reset deasserted 1 µs after the first) as `patches/linux/7.3.9/` for the oracle (A2.4).
   minikern's own glue (C1) does the full downstream order itself.
2. **The binding allows at most three clocks and one reset**, so a node with six clocks fails
   `dt-binding check` (A2.4's done-when).
   **Plan:** extend `img,powervr-rogue.yaml` with a `starfive,jh7110-gpu` branch (six clocks, two
   resets) in the same patch series. That is also the upstream form (A10.1).
3. **No GPU node** (A2.1).
   **Plan:** A2.4 writes it, starting from domibel's `f4426d014faa`:
   - `starfive,jh7110-gpu` + `img,img-bxe-4-32` + `img,img-rogue`;
   - the six clocks;
   - resets 21 and 22;
   - `power-domains = <&pwrc JH7110_PD_GPUA>`;
   - `interrupts = <82>`;
   - `dma-noncoherent`.
4. **The core rate is not assigned anywhere.** `gpu_root`'s parent and PLL2's rate are left to the
   firmware.
   **Plan:**
   - A1.5 reads `/sys/kernel/debug/clk/clk_summary` on the board and records `gpu_root`'s parent and
     rate and PLL2's rate here.
   - If GPU_CORE is not already 594 MHz (or what the board can run), the node gets
     `assigned-clocks = <&syscrg JH7110_SYSCLK_GPU_CORE>; assigned-clock-rates = <594000000>;`, with
     `gpu_root` → PLL2 named explicitly.
   **Measured 2026-12-18** (`/sys/kernel/debug/clk/clk_summary`, Linux 7.3.9 oracle, GPU node present):
   `pll2_out` 1,228.8 MHz, `gpu_root` parent PLL2 at 1,228.8 MHz, `gpu_core` **409.6 MHz** (÷3),
   `gpu_sys_clk` 307.2 MHz (from `isp_axi`), `gpu_apb` 51.2 MHz, `gpu_rtc_toggle` 2 MHz. So the core runs
   slower than downstream's 594 MHz, the safe direction. No `assigned-clocks` is added until the firmware
   boots; the rate is a tuning question, not a bring-up one.
   **minikern, 2026-12-19:** the same words in the same registers (root 0, core divider 3) and the same PLL2, read from its
   own registers (`crg_pll2_hz`): 1,228.8 MHz, core 409.6 MHz. `kernel/src/drivers/pvr/pvr_power.c` switches the clocks on in
   Linux's order; the firmware finds them all off, and the GPUA domain already on (`domains 07`).
5. **The PMU's hardware-event mask.** Downstream clears it (`starfive_pmu_hw_event_turn_off_mask(0)`)
   before enabling the clocks. Mainline's PMU driver has no such call: it switches domains only
   through the software-encourage sequence.
   **Plan:** the working mainline-based bring-up powers GPUA with the mainline driver and nothing else,
   so the mask is believed unnecessary for software power-on. A2.5 confirms it: the domain reports on
   and the core-ID registers read. If it fails there, the mask is the first suspect, and its register
   offset is taken from StarFive's `jh7110_pmu.c`.
6. **Rascal/dust power-up for this BVNC.** domibel's `f781bde6ec60` powers them through
   `RGX_CR_POWER_EVENT` (`0x0038`) before taking them out of soft reset; some bitfields are named
   `GUESS_*`.
   **Plan:** not needed to probe or to boot the firmware, but needed for render and compute jobs.
   Carried as a patch for the oracle when A7 reaches compute (A7.6). Its register writes are recorded
   by the A8.4 trace, so minikern's driver replays the *measured* sequence rather than the guessed
   field names.
7. **Driver cache maintenance on a non-coherent SoC.** Imagination traced the fragment-job hangs to two
   places (issue #3).
   **Plan:** carry Alessio Belle's debug patches (or their later form) for the oracle when A7 reaches
   T5. minikern's driver does the equivalent through `area_sync_*` (K2).
8. **The second `reg` window** (`0x0130_C000`, 64 KiB) is in StarFive's node but never mapped by their
   glue, and its purpose is undocumented.
   **Plan:** keep it out of the oracle's node unless the driver needs it, and note it in the register
   trace (A8.4) if anything ever touches it.
9. **No uncached memory without Svpbmt** (found 2026-12-18, A5). 7.3.9's powervr maps firmware memory
   with `pgprot_writecombine` and syncs only CPU-cached objects. On the U74 (no Svpbmt) that mapping is
   silently **cached**, so the non-coherent GPU never sees the CPU's writes: the firmware loads but
   never completes its boot handshake (`-110`). This is the "dma-coherency" finding of K2.2, met in
   practice.
   **Plan:** for the oracle, Bo Gan's XPbmtUC RFC v2 (patches 0004–0007, `CONFIG_ERRATA_SIFIVE_XPBMTUC`),
   as domibel's working kernel carries. minikern maps the same uncached alias itself (K2, C1).
