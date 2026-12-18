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
| Firmware processor | **MIPS** (the firmware image is ELF32, little-endian, `e_machine` = 8), entry `0xbfc00001` | read from `rogue_36.50.54.182_v1.fw` (2026-12-18). Not yet checked against what the driver selects (A5.1) |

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
- **Cache maintenance is required.** Without the SiFive L2 maintenance hook, "the FW handshake never
  completes" (commit `7240d995571a`). Imagination traced fragment-job hangs to missing cache maintenance
  in `pvr_queue_signal_done_fences` and `pvr_kccb_wait_for_completion` (issue #3, 2026-09-23).
- **The firmware heap shift is unchanged.** The firmware at `8a58f818` boots with mainline's
  `ROGUE_FW_HEAP_MIPS_SHIFT 24`. The 24 → 25 change in issue #2 was for an older BXM-4-64 image, not
  this core.

## Gaps against mainline (plan A2.3)

To be filled by A2.3: whether every clock, reset and power-domain entry above exists and works in
mainline v7.3.9's JH7110 clock, reset and PMU drivers, with a plan for each gap. The indices above come
from mainline's own binding headers, so the IDs exist. What is still to check is the behaviour: rate
setting on `gpu_root`/GPU_CORE, and the PMU event mask.
