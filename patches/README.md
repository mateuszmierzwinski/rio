# Out-of-tree patches

Patches RIO applies to third-party trees. They are kept as `.patch` files, never applied to vendored
copies. `tools/linux/build_linux.sh` applies `patches/linux/<version>/*.patch` in name order to a fresh
copy of the signed source on every build.

**Licence.** These patches change the third-party code they apply to and are under that code's licence:
- for Linux, GPL-2.0;
- inside `drivers/gpu/drm/imagination`, GPL-2.0-only OR MIT, per file.

They build the **Linux oracle** only. Nothing in them is copied into minikern (MIT) unless the file it
comes from offers MIT, and then it keeps its copyright line (`docs/gpu/GPU_BRINGUP_TASKS.md` §1, ground
rule 2).

## linux/7.3.9

| Patch | Author | What | Plan |
|---|---|---|---|
| 0001 dt-bindings: img,powervr-rogue: Add StarFive JH7110 | RIO | The `starfive,jh7110-gpu` + `img,img-bxe-4-32` compatible. For it only: six clocks (core, mem, sys, apb, core_clk, rtc), two resets (apb, doma), `dma-noncoherent`. Every other compatible keeps its limits. Adds a JH7110 example. | A2.4 |
| 0002 riscv: dts: jh7110: Add the GPU node | RIO, based on Dominique Belhachemi's node (`f4426d014faa`) | `gpu@18000000`, PLIC 82, PD GPUA, the six clocks in the binding's order, the two resets, `dma-noncoherent` | A2.4 |
| 0003 drm/imagination: enable JH7110's extra GPU clocks and secondary reset line | Dominique Belhachemi (`3833066ecdf4`, verbatim) | Optional `apb`/`core_clk`/`rtc` clocks and the optional `doma` reset, deasserted 1 µs after the first. Inert on every other SoC | A2.4 (gap 1 of `docs/gpu/jh7110-gpu-hw.md`) |

**Checked 2026-12-18** with dtschema 2026.12:
- `make dt_binding_check DT_SCHEMA_FILES=gpu/img,powervr-rogue.yaml` prints no message.
- `make CHECK_DTBS=y starfive/jh7110-starfive-visionfive-2-v1.3b.dtb` prints no message for the whole
  board.
- Control: swapping `mem` and `sys` in the example is reported (`clock-names:1: 'mem' was expected`).
  `dt_binding_check` **exits 0 even then**, so the criterion is "no messages", not the exit status.
