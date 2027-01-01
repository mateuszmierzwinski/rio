# Out-of-tree patches

Patches RIO applies to third-party trees. They are kept as `.patch` files, never applied to vendored
copies. `tools/linux/build_linux.sh` applies `patches/linux/<version>/*.patch` in name order to a fresh
copy of the signed source on every build.

**Licence.** These patches change the third-party code they apply to and are under that code's licence:
- for Linux, GPL-2.0;
- inside `drivers/gpu/drm/imagination`, GPL-2.0-only OR MIT, per file;
- for GTK (`gtk3/`), LGPL-2.1-or-later (its section below);
- for Mesa (`mesa/`), MIT.

The Linux patches build the **Linux oracle** only. Nothing in them is copied into minikern (MIT) unless the file it
comes from offers MIT, and then it keeps its copyright line (`docs/gpu/GPU_BRINGUP_TASKS.md` §1, ground
rule 2).

## mesa/26.3.2

Applied by `tools/toolchain/build_userland_musl.sh` (`apply_mesa_patches`, the `mesa` and `mesagl` stages) to a
fresh copy of Mesa's release tarball, in name order; the stages' names carry a hash of these files. **Licence: MIT,
as the files they change.** `docs/gpu/mesa-on-rio.md` says what each is for, how it was measured, its control
switch, and what to do with it when Mesa is updated.

| Patch | Author | What | Plan |
|---|---|---|---|
| 0001 pvr: test depth before the fragment shader when it cannot matter | RIO | A fragment shader that cannot end a fragment or change its depth is treated as having declared early tests, so its draws are no longer punch-through and hidden pixels are not shaded | E2.15 |
| 0002 zink: no robust buffer access and no dynamic colour write enable on pvr | RIO | Two device features Zink enabled that the PowerVR driver pays for in every fragment shader | E2.15 |
| 0003 pvr: no coverage code in the shader of a plainly single-sampled pipeline | RIO | The alpha-to-coverage step and the sample-mask check are left out of shaders whose pipeline is known to need neither | E2.15 |
| 0004 pvr: no helper-invocation guard on the output of a shader that ends no fragment | RIO | The framebuffer read and select that kept helper invocations from writing, for shaders that cannot make one | E2.15 |
| 0005 pvr: one spill and one scratch allocation a stage for a command buffer | RIO | Kernel buffers made, mapped and freed at every draw that followed a bind: 2 ms of the processor a draw | E2.15 |
| 0006 pvr: small buffers given back are kept and handed out again | RIO | Two kernel buffers created and destroyed every frame | E2.15 |
| 0007 pvr: dynamic renders of one shape share a render state, kept for the next | RIO | A free list, a render target dataset and five buffers made and destroyed in the kernel every frame that renders dynamically (zink) | E2.15 |
| 0008 pvr: an image with an explicit plane layout begins at the plane's offset | RIO | An imported plane's offset was ignored in release builds: a shifted picture, or the wrong plane | E2.15, E3.9 |
| 0009 pvr: a null uniform buffer is a page of zeroes, and uniform loads are not guarded | RIO | Every uniform read tested for a null descriptor in every fragment (zink enables the feature): half of a simple shader's length | E2.15 |
| 0010 pvr: the end-of-tile and load programs of a render are kept for the next | RIO | Two shader programs compiled from scratch for every render, every frame: gears 174 -> 241 frames a second | E2.15 |
| 0011 pco: a strided texture's second state word is read in its own layout | RIO | `textureSize()` of a linear image (every imported dma-buf) answered half its size: the shader library read the strided texture's second state word as the ordinary one, and took its level count for a base level. Firefox drew video frames taken as GPU buffers into a quarter of their place. | none: a wrong answer |
| 0012 pvr: a queue may be asked for at high global priority | RIO | High priority was refused before the kernel was asked, though the kernel has it and decides who may. The display server asks for it. | none measured by itself |
| 0013 pvr: a null texture is one texel of zeroes, and reads of a texture are not guarded | RIO | Every sample of a texture tested the four words of its state for "null" and sat inside an if, in every fragment. A null sampled image is written as one texel of the page of zeroes instead and reads are not guarded (questions about a texture still are). | a 1080p frame from two textures 50.1 ms -> 37.6 ms |
| 0014 pvr: compiled shaders kept in the pipeline cache | RIO | Every pipeline compiled its shaders (NIR's passes, then the PowerVR compiler) at every run: the driver was handed the pipeline cache and did not use it. What a compile leaves behind is now kept there under a key of everything the compile reads, and read back from zink's saved cache data or Mesa's disk cache at the next run. Built and checked on the build host; not yet run on the board. | Firefox's start: about 2 s of its render thread (`docs/ui/firefox-optimisation-plan.md`) |

## gtk3/3.24.52

Applied by `tools/toolchain/build_gtk_musl.sh` (the `gtk3` stage) to a fresh copy of GTK's release tarball, in
name order; the stage's name carries a hash of these files, so a changed patch builds GTK again. **Licence:
LGPL-2.1-or-later, as GTK.** They change the GTK libraries the board's programs load (shared objects, so the
LGPL's terms on replacing the library hold); nothing in them is copied into RIO's own MIT code.

| Patch | Author | What | Plan |
|---|---|---|---|
| 0001 gdk/wayland: announce decorations through xdg-decoration | RIO | GDK binds `zxdg_decoration_manager_v1` (MIT, wayland-protocols), prefers server-side decorations when it is there, asks for each toplevel's decoration before its first commit in the mode GTK chose (client-side for a header-bar window), and destroys it before its toplevel. displayd then draws no tab on a window that draws its own title bar, and GTK draws none on one that does not (Matt's decision, 2026-12-22) | E4.3, E4.9 |

## linux/7.3.9

| Patch | Author | What | Plan |
|---|---|---|---|
| 0001 dt-bindings: img,powervr-rogue: Add StarFive JH7110 | RIO | The `starfive,jh7110-gpu` + `img,img-bxe-4-32` compatible. For it only: six clocks (core, mem, sys, apb, core_clk, rtc), two resets (apb, doma), `dma-noncoherent`. Every other compatible keeps its limits. Adds a JH7110 example. | A2.4 |
| 0002 riscv: dts: jh7110: Add the GPU node | RIO, based on Dominique Belhachemi's node (`f4426d014faa`) | `gpu@18000000`, PLIC 82, PD GPUA, the six clocks in the binding's order, the two resets, `dma-noncoherent` | A2.4 |
| 0003 drm/imagination: enable JH7110's extra GPU clocks and secondary reset line | Dominique Belhachemi (`3833066ecdf4`, verbatim) | Optional `apb`/`core_clk`/`rtc` clocks and the optional `doma` reset, deasserted 1 µs after the first. Inert on every other SoC | A2.4 (gap 1 of `docs/gpu/jh7110-gpu-hw.md`) |
| 0004 riscv: alternative: Add an ALTERNATIVE_3 macro | Samuel Holland (`038b420ffc90` on domibel/linux `jh7110_dc8200_hdmi_v7.3-rc5`, verbatim) | The three-way alternative 0007 builds on | A5 (gap 9) |
| 0005 riscv: alternatives: support auipc+load pair | Bo Gan, XPbmtUC RFC v2 1/3 (`9e155211872c`, verbatim) | Lets a patched alternative load a variable PC-relatively | A5 (gap 9) |
| 0006 riscv: errata: sifive: support auipc/load pair in patched alternatives | Bo Gan, RFC v2 2/3 (`728d2f2deacd`, verbatim; applies with offsets) | The SiFive errata patcher relocates such pairs | A5 (gap 9) |
| 0007 riscv: errata: sifive: Add an "errata" to simulate Svpbmt on cores without | Bo Gan, RFC v2 3/3 (`2ac14e43fd95`), **rebased onto 7.3.9** as its `[RIO: …]` line says: the entry follows 7.3.9's `mal-9092`, `ERRATA_SIFIVE_XPBMTUC` is 3 | `CONFIG_ERRATA_SIFIVE_XPBMTUC`: on `starfive,jh7110`, PTE bit 32 selects the uncached DRAM alias (PA + 0x4_0000_0000), so `pgprot_writecombine`/`pgprot_noncached` really are uncached. Not merged upstream (RFC); domibel's working kernel carries it | A5 (gap 9) |

| 0008 drm/imagination: power up rascal+dust via RGX_CR_POWER_EVENT on BXE-4-32 | Icenowy Zheng, co-developed by Dominique Belhachemi (`f781bde6ec60`, verbatim) | Before Rascal and Dust leave soft reset, for BVNC 36.50.54.182 only: one GPU-internal power-event request, a bounded wait for POWER_COMPLETE, clear. Without it every transfer, compute and fragment job hung ("Guilty lockup", DM Compute) and T3–T7 failed (`refs/linux-oracle/ladder/2026-12-18-ladder-before-rascaldust.json`). Some fields are `GUESS_*`; the register trace (A8.4) records what it actually does | A7 (gap 6) |

| 0009 drm/imagination: RIO debug: trace register accesses and CCB commands | RIO | **Oracle-only debug aid, off by default** (`powervr.rio_trace=1`): every register read, write and poll, and every KCCB sent and FWCCB received (slot, type, raw bytes), to the ftrace buffer via `trace_printk`. Its output is what minikern's driver replays. Never for upstream | A8.4, A8.5 |

0004–0007 are under `arch/riscv` (GPL-2.0). Like the rest, they build the oracle only: minikern does its own
uncached mapping of the same alias (K2), from the TRM and our own reading, not from this code.

**Checked 2026-12-18** with dtschema 2026.12:
- `make dt_binding_check DT_SCHEMA_FILES=gpu/img,powervr-rogue.yaml` prints no message.
- `make CHECK_DTBS=y starfive/jh7110-starfive-visionfive-2-v1.3b.dtb` prints no message for the whole
  board.
- Control: swapping `mem` and `sys` in the example is reported (`clock-names:1: 'mem' was expected`).
  `dt_binding_check` **exits 0 even then**, so the criterion is "no messages", not the exit status.
