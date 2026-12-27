# Mesa on RIO: what is patched, why, and what to do when Mesa is updated

RIO builds Mesa 26.3.2 twice for the board (`tools/toolchain/build_userland_musl.sh`): the Imagination Vulkan
driver (`build_mesa`, `/usr/lib/libvulkan_powervr_mesa.so`) and OpenGL ES through Zink (`build_mesagl`,
`/opt/rio/gl/lib`). Since 2026-12-26 both are built **with RIO's patches**, by the operator's word ("we can optimize
Mesa for this board"). This file is the record: what each patch does, how it was measured, and the path to follow
when the Mesa version changes. Measurements and the reasoning behind them are in `userland/ui/accel/README.md`
("Solid first") and `tests/gpu/gl/README.md`.

## The one fact the patches follow from

The board's GPU (PowerVR BXE-4-32) is at its rating: four pixels a clock **for each instruction group of the
fragment shader**. At 409.6 MHz a pixel costs about 0.6 ns for every instruction group it executes, so a shader of
90 groups fills 18 megapixels a second and one of 12 fills 140. Storing a finished picture (1.3 ms at 720p) and
rejecting a pixel by depth (next to nothing) are fast. Everything that makes the board's graphics slow is therefore
one of two things:

1. **a pixel shaded that nobody sees**, because the draw was submitted in a way that forbids the hardware to
   test before it shades (punch-through, translucent);
2. **instructions in the shader that the program did not ask for.**

`PCO_DEBUG_PRINT=fs,stats` (and `nir`) on the board prints every fragment shader as compiled and its
`inst group count`: that number is the price of a pixel. Look there first.

## The patches (`patches/mesa/26.3.2/`, MIT as Mesa)

| Patch | Changes | What it removes | Control |
|---|---|---|---|
| 0001 pvr: test depth before the fragment shader when it cannot matter | `src/imagination/vulkan/pvr_arch_pipeline.c` | Every shader without `early_fragment_tests` got a helper-invocation discard and was drawn punch-through: shaded on every fragment of every primitive. A shader that cannot end a fragment, writes no depth, stencil or sample mask, has no side effects, and whose pipeline has no alpha to coverage and no depth copy, is now treated as having declared early tests | `PVR_NO_AUTO_EARLY_TESTS=1` |
| 0002 zink: no robust buffer access and no dynamic colour write enable on pvr | `src/gallium/drivers/zink/zink_screen.c` | Zink enabled `robustBufferAccess` (the driver then compiles a bounds check around every uniform read) and used `VK_EXT_color_write_enable` as dynamic state (the driver then makes every shader read the framebuffer and select per channel, which also makes every draw translucent). Both off for the open PowerVR driver; robust GL contexts are not offered | `ZINK_PVR_ROBUST_BUFFER_ACCESS=1`, `ZINK_PVR_COLOR_WRITE_ENABLE=1` |

Each control restores Mesa's behaviour in a running program, so a suspected regression is checked in one run.

### Measured (the board, 2026-12-26, frames a second)

| | unpatched | patched |
|---|---|---|
| gears 1280x720 | 35.9 | 50.5 |
| gears 640x360 | 82.0 | 101.1 |
| teapot 1280x720 | 37.1 | 57.9 |
| teapot 640x360 | 67.0 | 92.6 |

"Unpatched" is the same libraries with the three controls set. gears' fragment shader went from 90 instruction
groups to 85 with 0001 and the robust change, then lost its framebuffer read with the colour-write change.

### Correctness checked

- the ladder (`/usr/lib/rio/gpu/run_ladder.sh`): 7 of 7, every checksum the Linux oracle's
  (`refs/linux-oracle/ladder`);
- `tests/gpu/gl/eglprobe` and `eglscanout`: the checksums they had before;
- gears, teapot and the accelerant's scenes looked at (`-ppm`).

Not run yet: Khronos' conformance suites (`.cache/b5/deqp`) with the patches. Until they have been, 0001 is the
patch to suspect first for a wrong picture (`PVR_NO_AUTO_EARLY_TESTS=1`).

## Known cost left in Mesa (not patched yet)

- **Boilerplate after every fragment shader** (`pco_nir_pvfio.c`): a sample-mask check with a discard, coverage,
  and a guarded write of the output: about twenty instruction groups, most of them dead for a single-sampled
  target with early tests.
- **Uniform reads through a null-descriptor check**, one memory load a component (`pco_nir_lower_null_descriptors`;
  Zink requires `nullDescriptor`): gears' three colour components are three guarded loads on every pixel.
- **Register moves the compiler does not fold** (`mbyp` groups): about a third of a long shader.
- **Blending** is done in the shader by reading the framebuffer, so a blended draw is translucent. RIO's own
  renderer works around it (solid quads first, `userland/ui/accel`).

## When Mesa is updated

1. Put the new tarball's pin into `build_userland_musl.sh` and copy `patches/mesa/<old>` to `patches/mesa/<new>`;
   change the three places in the script that name the directory. The stage names carry the patches' hash, so both
   Mesa builds run again.
2. `apply_mesa_patches` stops the build at the first patch that does not apply. For each one that does not:
   - **0001**: look in the new `pco_nir_pvfio.c` (`lower_isp_fb`) whether a shader without early tests still gets
     `discard_cond` for helper invocations. If upstream no longer does that, or sets early tests itself, drop the
     patch. Otherwise carry it to wherever the fragment shader's data is prepared before `pco_lower_nir`.
   - **0002**: look in `zink_screen.c` whether the device is still created with every supported feature
     (`pEnabledFeatures = &screen->info.feats.features`) and whether `have_EXT_color_write_enable` still decides
     the dynamic state. Carry the two assignments to a place that runs after the driver is identified and before
     the device is created and the caps are filled.
3. Build, put both on the board (below), and run, in this order: the ladder; `eglprobe`, `eglscanout`; `glinfo`;
   `gears` and `teapot` with and without the controls; `acceldemo -offscreen -windows 4` and `-windows 107`. The
   patched figures must not be below this file's table, and the pictures must be the same with a control set.
4. Print gears' fragment shader (`PCO_DEBUG_PRINT=fs,stats ./gears -seconds 0.2`): **if its instruction group
   count went up, find out why before accepting the update.** A new lowering pass that adds ten groups to every
   shader costs a tenth of the board's fill rate and shows in no test.
5. Update this file's table and `tests/gpu/gl/README.md`.

## Putting a rebuilt Mesa on the board by hand

The build trees are `.cache/b5/build/mesa` and `.cache/b5/build/mesa-gl` (after a full run of the script). To
rebuild one after an edit: `PATH="$HOME/.cache/rio-b5-tools/bin:$PWD/.cache/b5/hosttools/bin:$PATH"
PKG_CONFIG_SYSROOT_DIR=$PWD/.cache/b5/staging ninja -C build` in that tree (the venv has meson and mako, the
host tools are Mesa's own shader compilers). The results are
`build/src/imagination/vulkan/libvulkan_powervr_mesa.so` (to `/usr/lib/`) and
`build/src/gallium/targets/dri/libgallium-26.3.2.so` (to `/opt/rio/gl/lib/`); strip them with the cross toolchain's
`strip`, and keep the board's previous file beside the new one (`*.prev-<date>`). An edit made this way is written
back into a patch file with `diff -u` against the tarball's file before anything is committed: the patches, not
the build tree, are the source.
