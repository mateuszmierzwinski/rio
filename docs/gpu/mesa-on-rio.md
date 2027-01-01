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

And a third, on the processor's side: the board's U74s are slow, and a system call a draw is a millisecond.
`/proc/drmcalls` counts every DRM request with its time; a frame that makes buffer objects (request 0x41) in
proportion to its draws has found another place like patch 0005's.

`PCO_DEBUG_PRINT=fs,stats` (and `nir`) on the board prints every fragment shader as compiled and its
`inst group count`: that number is the price of a pixel. Look there first.

## The patches (`patches/mesa/26.3.2/`, MIT as Mesa)

| Patch | Changes | What it removes | Control |
|---|---|---|---|
| 0001 pvr: test depth before the fragment shader when it cannot matter | `src/imagination/vulkan/pvr_arch_pipeline.c` | Every shader without `early_fragment_tests` got a helper-invocation discard and was drawn punch-through: shaded on every fragment of every primitive. A shader that cannot end a fragment, writes no depth, stencil or sample mask, has no side effects, and whose pipeline has no alpha to coverage and no depth copy, is now treated as having declared early tests | `PVR_NO_AUTO_EARLY_TESTS=1` |
| 0002 zink: no robust buffer access and no dynamic colour write enable on pvr | `src/gallium/drivers/zink/zink_screen.c` | Zink enabled `robustBufferAccess` (the driver then compiles a bounds check around every uniform read) and used `VK_EXT_color_write_enable` as dynamic state (the driver then makes every shader read the framebuffer and select per channel, which also makes every draw translucent). Both off for the open PowerVR driver; robust GL contexts are not offered | `ZINK_PVR_ROBUST_BUFFER_ACCESS=1`, `ZINK_PVR_COLOR_WRITE_ENABLE=1` |

| 0003 pvr: no coverage code in the shader of a plainly single-sampled pipeline | `src/imagination/pco/pco_nir.c`, `pco_nir_pvfio.c`, `pco_data.h`, `pco_internal.h`, `src/imagination/vulkan/pvr_arch_pipeline.c` (after 0001) | Every shader worked out on every pixel whether alpha to coverage is on and whether its sample is in the sample mask. For a pipeline made with one sample, its mask bit set, no alpha to coverage and none of them dynamic, the alpha-to-coverage lowering is not run and the sample check is not added. A shader of an interpolated colour: 24 instruction groups to 17 | `PVR_NO_PLAIN_COVERAGE=1` |
| 0004 pvr: no helper-invocation guard on the output of a shader that ends no fragment | `src/imagination/pco/pco_nir_pvfio.c` (after 0003) | With early tests every colour store was guarded: the framebuffer read back and kept where the invocation is a helper. For a shader with no discard in a plain-coverage pipeline the only helpers are pixels the primitive does not cover, and the hardware does not write those. An interpolated colour: 17 instruction groups to 8; gears' shader 85 to 64 | `PVR_HELPER_GUARD=1` |
| 0005 pvr: one spill and one scratch allocation a stage for a command buffer | `src/imagination/vulkan/pvr_arch_cmd_buffer.c`, `pvr_cmd_buffer.h` | **Processor time, not GPU time.** At every draw after a descriptor set or a pipeline was bound, each stage's spill and scratch memory was allocated anew (384 KiB for a vertex shader with a 48-byte constant array): new kernel buffers made, mapped into the GPU and freed, about 2 ms a draw. A command buffer's draws now share one allocation a stage | `PVR_INSTANCE_MEMORY_PER_DRAW=1` |
| 0006 pvr: small buffers given back are kept and handed out again | `src/imagination/vulkan/pvr_bo.c`, `pvr_bo.h`, `pvr_arch_device.c` | **Processor time.** Every frame created and destroyed two kernel buffers (its control stream, and a suballocator's backing that a large allocation had evicted). Freed plain buffers up to 1 MiB are kept mapped, eight at most, and reused by size | `PVR_NO_KEPT_BUFFERS=1` |
| 0007 pvr: dynamic renders of one shape share a render state, kept for the next | `src/imagination/vulkan/pvr_device.c`, `pvr_device.h`, `pvr_framebuffer.h`, `pvr_arch_cmd_buffer.c` | **Processor time, the largest so far.** Every `vkCmdBeginRendering` (zink renders so) built a render state and the command buffer's reset destroyed it: a free list, a render target dataset and five buffers in the kernel a frame. A state depends on the render's shape only, so renders of one shape share one, as renders through one framebuffer always have, and eight idle ones are kept | `PVR_NO_RENDER_STATE_CACHE=1` |
| 0008 pvr: an image with an explicit plane layout begins at the plane's offset | `src/imagination/vulkan/pvr_image.c`, `pvr_image.h` | **A wrong picture.** An imported image's plane offset (`VkSubresourceLayout.offset`; EGL's `EGL_DMA_BUF_PLANE0_OFFSET_EXT` through zink) was refused by an assert only, so a release build sampled from the memory's start. Needed for a decoder's NV12 chroma plane and for pictures that are parts of larger buffers | none: it is a correction |
| 0009 pvr: a null uniform buffer is a page of zeroes, and uniform loads are not guarded | `src/imagination/pco/pco_nir.c`, `pco_nir_lower_null_descriptors.c`, `pco_internal.h`, `src/imagination/vulkan/pvr_arch_descriptor_set.c`, `pvr_arch_cmd_buffer.c` | **GPU time a pixel, the largest so far.** zink requires and enables `nullDescriptor`, and every uniform read was then wrapped in a test for a null descriptor worked out in each fragment: 30 of the 64 instruction groups of a lit shader. A null uniform buffer is written as the device's page of zeroes, which reads as the feature demands with no test | `PVR_GUARD_UNIFORM_LOADS=1` |
| 0010 pvr: the end-of-tile and load programs of a render are kept for the next | `src/imagination/vulkan/pvr_usc.c`, `pvr_usc.h`, `pvr_arch_mrt.c`, `pvr_arch_cmd_buffer.c` | **Processor time, and the largest single gain.** Two shader programs were generated for every render: the end-of-tile program and the one that clears or loads the attachments. Each was a NIR shader built, lowered, compiled and encoded from a few words that say the render's shape, the same words every frame (881 and 885 builds in 881 frames of gears). They are kept by exactly the words their generators read, 512 at most, for the life of the process; only the upload into the job's memory is each render's own. | `PVR_NO_KEPT_PROGRAMS=1` |
| 0011 pco: a strided texture's second state word is read in its own layout | `src/imagination/pco/usclib/tex.cl` | **A wrong answer.** `textureSize()` of a linear image, which every imported dma-buf is, was half the image's size (and `textureQueryLevels()` the low bits of its stride): the shader library unpacked `TEXSTATE_STRIDE_IMAGE_WORD1` as the ordinary second word. Found 2026-12-27 when Firefox drew a video frame taken as a GPU buffer into the top left quarter of its place and smeared the rest (WebRender divides texel coordinates by `textureSize()`). `tests/gpu/gl/vpuframe` asks it in both shader stages and fails on the driver before; stills, the ladder and the 519 chosen Khronos cases are the same with and without. | none |
| 0012 pvr: a queue may be asked for at high global priority | `src/imagination/vulkan/pvr_arch_queue.c`, `pvr_physical_device.c` | `VK_QUEUE_GLOBAL_PRIORITY_HIGH` is offered and passed to the kernel (which wants CAP_SYS_NICE); it was refused in the driver. displayd's renderer asks for it (`gh_vk_options.high_priority`; `ACCEL_USUAL_PRIORITY=1` is the way it was): its contexts are priority 2 in KDL's `pvr_ctx`. By itself it did not change displayd's frame rate under a busy client. | none measured |
| 0013 pvr: a null texture is one texel of zeroes, and reads of a texture are not guarded | `src/imagination/pco/pco_nir.c`, `pco_nir_lower_null_descriptors.c`, `pco_internal.h`, `src/imagination/vulkan/pvr_arch_descriptor_set.c`, `pvr_arch_device.c`, `pvr_device.h` | The texture half of 0009. With `nullDescriptor` on, every sample was wrapped in a test of its descriptor's four state words and an if. A null sampled image (alone or with a sampler) is now written as the state of one texel of the device's zero page, which reads (0, 0, 0, 0) untested; samples, fetches and gathers are not guarded, `textureSize` and the other questions are (and answer 1x1 for a null texture, where they answered 0). **`tests/gpu/gl/vpuframe -time` (two textures a fragment, 1080p, decode included): 50.1 ms -> 37.6 ms a frame.** Stills, the video frame's checksum, the list picture, the ladder, the 519 chosen Khronos cases and 220 of its sampler cases (`binding_model.shader_access…sampler`) are the same with and without; `tests/gpu/gl/nulltex` samples with nothing bound and reads the same, no GPU reset. A descriptor never written is not covered, as before. | `PVR_GUARD_TEXTURE_READS=1` |
| 0014 pvr: compiled shaders kept in the pipeline cache | `src/imagination/vulkan/pvr_arch_pipeline.c`, `pvr_arch_device.c`, `pvr_device.h` | **Processor time when a program starts.** Every pipeline compiled its shaders from SPIR-V each time it was created, in every run: the NIR passes and the PowerVR compiler. The driver was handed the application's pipeline cache and did not look at it. What the compile leaves behind (each stage's binary, its `pco_data`, its statistics, and the fragment shader's inputs) is now an object of that cache, under a key of everything the compile reads. See "Compiled shaders kept (0014)" below | `PVR_SHADER_CACHE=0` |

Each control restores Mesa's behaviour in a running program, so a suspected regression is checked in one run.

### Measured (the board, 2026-12-26, frames a second)

| | unpatched | 0001 + 0002 | + 0003 | + 0004 | + 0004, core at 614 MHz |
|---|---|---|---|---|---|
| gears 1280x720 | 35.9 | 50.5 | 53.8 | 71.0 | 88.9 |
| gears 640x360 | 82.0 | 101.1 | | 122.2 | 136.7 |
| teapot 1280x720 | 37.1 | 57.9 | 60.6 | 74.0 | 93.8 |
| teapot 640x360 | 67.0 | 92.6 | | 106.4 | 127.2 |
| the accelerant, one opaque full-screen layer | | 143 | 189 | 363 | 413 |
| the accelerant, nine opaque layers | | 138 | 178 | 329 | 407 |
| the accelerant, four windows | | 33.6 | 33.1 | 33.6 | 34.0 |

With 0005 (core at 614 MHz): 45 draws, each after a descriptor set was bound, take 2.4 ms to record instead of 91;
the accelerant's four windows go from 34 to 87 frames a second and its eight from 18 to 68. gears and teapot draw
three and one draws a frame and gain a few percent (89 to 92, 94 to 93).

With 0006 (core at 614 MHz): kernel buffers created over the same two test runs 2,655 -> 601; recording a frame
of nine draws 3.1 ms -> 1.8 ms; gears 95.5 FPS and teapot 96.7 on an idle desktop.

With 0007 (2026-12-27): gears 96 -> 120 FPS and teapot 98.5 -> 125 at 1280x720; gears 150 -> 235 and an empty
frame 177 -> 405 at 640x400 (a frame's fixed cost 5.6 ms -> 2.5 ms). The still pictures are the same to the
byte, the ladder's checksums are the oracle's.

With 0009 (2026-12-27): gears 120 -> 173 FPS and teapot 124 -> 168 at 1280x720; gears 235 -> 277 at 640x400; the
gears' fragment shader 64 -> 34 instruction groups (720 -> 376 bytes). The still pictures are the same to the
byte, the ladder's checksums are the oracle's.

With 0010 (2026-12-27): gears 174 -> 241 FPS and teapot 171 -> 229 at 1280x720; gears 277 -> 512 at 640x400;
gears in a window on the desktop 129 -> 235. The still pictures at two angles are the same to the byte with the
programs kept, built every frame, and with the driver before; the ladder is 7 of 7. **How it was found:** the
kernel's `/proc/spacecalls` showed thirteen `mmap`/`munmap` pairs a frame of 36 KiB and 8 KiB; a preload
library that counts `malloc` by size and caller named NIR's allocators inside the driver; a counter in each
generator said which two ran every frame.

"Unpatched" is the same libraries with the first three controls set; all but the last column are with the GPU's
core at 409.6 MHz. The last is the kernel's change of the same day (`minikern.pvrclk=3` is the old clock), not
Mesa's. Four windows gained from none of these: their time was the processor's, which 0005 cured.

### Compiled shaders kept (0014)

**Measured on the board, 2027-01-01** (Firefox 153.9 in RIO's window on the GPU, launch to its first
navigation, three starts each on a warm profile): **8.0 s with it, 9.1 s with `PVR_SHADER_CACHE=0`**. A start
makes 26 graphics pipelines: all misses the first time, 4 and then 8 hits in the next two, and all 26 hits from
the third start on and after a reboot (7.8 to 7.9 s). The picture is the same: of four screenshots drawn from
hits, three are byte for byte the one drawn with the cache off (outside an animated picture) and the fourth
differs in the toolbar alone; eighteen shots in all show the page whole. The desktop's own renderer is not
cached (it makes its pipelines with a render pass) and composes as before; `rio-gears` runs at 247 frames a
second. The Go gate passes with it.


**Why.** A sampling profile of Firefox starting (2027-01-01, `docs/ui/firefox-optimisation-plan.md`) had its render
thread inside `libvulkan_powervr_mesa.so` for 1,800 of 2,970 samples, about 2 s: `nir_opt_*`, `nir_algebraic_impl`,
`match_expression`, then `pco_ra_func`, `ra_allocate`, `pco_opt`, `pco_dce`. The driver is built `-O3`; the time is
the work, and the work was the same at every start.

**What is kept, and where.** One object for a pipeline's shaders (`struct pvr_compiled_shaders`): for each stage the
`pco_data` with its bindings and `xfb_info`, the binary and the statistics, and the fragment shader's inputs with
their interpolation. The runtime's pipeline cache (`vk_pipeline_cache`) keeps it three ways:
- in memory, for as long as the application's `VkPipelineCache` lives;
- in `vkGetPipelineCacheData()`. Zink has one `VkPipelineCache` a GL program, saves its data in zink's own disk
  cache and gives it back when the program is made again in a later run. No change to zink was needed;
- in Mesa's disk cache (`~/.cache/mesa_shader_cache`, or `MESA_SHADER_CACHE_DIR`), which the runtime reads on a
  miss and writes when an object is added. A pipeline made with no `VkPipelineCache` reaches it too, through a cache
  of the device's own that holds nothing in memory.

**The key** is a BLAKE3 of everything the compile reads. The list is the comment at `pvr_graphics_shaders_key` and
`pvr_shaders_key_begin` in `pvr_arch_pipeline.c`: the cache's version, the driver's build id, the GPU, every enabled
device feature, the switches of patches 0001, 0003, 0004, 0009 and 0013, the pipeline's flags, each stage as the
runtime hashes it, the pipeline layout (set layouts, bindings, immutable samplers' conversions, push constant
ranges), the vertex input state, the render's formats and view mask with the MRT setup made from them, the blend
and multisample state, and which state is dynamic. **A wrong hit is a wrong picture; a miss only costs time.** So
what the key cannot cover is not cached:
- a pipeline made for a `VkRenderPass`. Its compile reads the pass, the subpass and the hardware setup made for
  them. Zink renders dynamically, so its pipelines are cached. The display server's renderer
  (`userland/ui/accel/src/accel_vk.c`) and the ladder have a render pass: theirs compile every time, as before.
  To cache them the key needs the fields `pvr_init_fs_outputs`, `pvr_setup_fs_outputs` and the two input
  attachment functions read of the pass;
- a pipeline that captures its internal representations (it needs the NIR);
- everything, while `PCO_DEBUG`, `PCO_DEBUG_PRINT`, `PCO_SKIP_PASSES`, `NIR_DEBUG` or a `MESA_SPIRV_*` debug variable
  is set. `PCO_DEBUG_PRINT=fs,stats` therefore still prints every shader.

After the lookup a hit and a miss go the same way: the rest of pipeline creation reads the object, never the NIR or
the compiler's shader. A pipeline from a stored compile is built by the same code from the same bytes as one from a
fresh compile.

**Controls.** `PVR_SHADER_CACHE=0`: nothing is looked up or kept, every pipeline compiles.
`PVR_SHADER_CACHE_STATS=1` prints one line when the device is destroyed
(`pvr: shader cache: H hits (.. ms), M misses and N not cached (.. ms compiling)`); `=2` also prints a line for every
pipeline, for a program that exits without destroying its device. `MESA_SHADER_CACHE_DISABLE=true` takes Mesa's disk
cache away and leaves zink's saved data.

**How to measure.** Run a GL program twice with `PVR_SHADER_CACHE_STATS=2`. The first run is all misses and their
compile time; the second must be all hits, a few tenths of a millisecond each. Then the pictures: every still
compared to the byte between `PVR_SHADER_CACHE=0`, a first run, and a second run (gears and teapot at a fixed angle,
the accelerant's scenes, `vpuframe`, `eglprobe`, `eglscanout`), and Firefox's start timed with and without.

**State on 2027-01-01: built, not measured.** The patch applies after 0001 to 0013 and the driver cross-builds. On
the build host a test program built with the driver's sources (not in the repository) wrote the stored blob, read
it back and compared, and read 22,385 cut blobs and 80,000 damaged ones under the address and undefined-behaviour
sanitizers: the cut ones are all turned away, none reads outside its bytes. **It has not run on the board**: no
hit has been seen on the GPU, and no picture compared.

### Correctness checked

- the ladder (`/usr/lib/rio/gpu/run_ladder.sh`): 7 of 7, every checksum the Linux oracle's
  (`refs/linux-oracle/ladder`), after each patch and again at 614 MHz;
- `tests/gpu/gl/eglprobe` and `eglscanout`: the checksums they had before;
- gears and teapot at a fixed angle (`-angle 33 -ppm`): the same picture to the byte with 0004 on and off, and
  at both clocks; the accelerant's scenes the same with 0003 and with 0004 on and off;
- gears, teapot and the accelerant's scenes looked at (`-ppm`).

**How 0004 was decided**, since it rests on what the hardware does and not on a document: the guard was taken
out behind a switch, and every picture above was compared with and without it. They are the same to the byte:
6,400 triangles' edges at several angles, the ladder's seven tests against a reference made by Linux, rectangles
and one-pixel lines. Mesa's own internal shaders have never had the guard. That is evidence, not proof: a
picture with stray pixels along edges is this patch's signature (`PVR_HELPER_GUARD=1`).

**Khronos' cases for 0010 (2026-12-27), by name on the board, with the programs kept and with
`PVR_NO_KEPT_PROGRAMS=1`:** 519 cases of clears within a render pass, load and store operations and attachment
clearing: 393 pass and 126 are not supported both ways, none fails, and every case ends the same way
(`refs/minikern/2026-12-27-mesa-0010-kept-programs.txt`). This build of the suite has no top-level render-pass
group and its draw groups want data files the board does not hold; the oracle's list was not run again for it.

**Khronos' tests with the patches (2026-12-27, after the sixth, seventh, eighth and ninth):** the 16,943 cases
of `refs/linux-oracle/deqp` (`tools/linux/run_cts_minikern.sh .cache/b5/deqp`): 12,299 Pass, 4,644 NotSupported,
**none differing from Linux's result with Mesa as released**, in 28 minutes each time, the core at 614.4 MHz and
the desktop composed on the GPU throughout (`refs/minikern/2026-12-27-deqp-with-mesa-patches.txt`).
**What that list is worth: little, for these patches.** It is what the oracle ran: API information and memory
cases almost entirely (2,220 `api.info.unsupported_image_usage`, the format-property queries, 496
`memory.zero_initialize_device_memory`), five cases that touch robustness, none that draws with a shader of
any length. It says the driver still answers and allocates as Linux's does. What says the pictures are right
is the ladder's seven checksums, the GL probes, the benchmarks' still pictures compared to the byte, and for
0009 the suite's own null-descriptor cases run by name: the 792 of `dEQP-VK.robustness.robustness2.*` that
name `null_descriptor` and `uniform_buffer` end the same way, case for case, with the patch and with its control
(216 pass, 576 are not supported on this device, none fails). **Run it again after every change to a patch,
and run the cases that exercise what the patch touches.**

## Known cost left in Mesa (not patched yet)

- **What is left around every fragment shader** after 0004 (eight groups for an interpolated colour): six groups
  of branches around the iteration that do nothing visible (`imadd32`, `br.next` twice, before and after
  `ditrp.pixel`), which may be a rule of the hardware's and are not understood.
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
   - **0003**: look in `pco_nir.c` whether `pco_nir_lower_alpha_to_coverage` and `pco_nir_lower_sample_mask_out`
     are still run for every fragment shader that is not internal. If upstream keys them on the pipeline's state,
     drop the patch.
   - **0004**: look at `handle_early_frag` in `pco_nir_pvfio.c`. If the guard is still there for every store,
     carry the patch; after any change in how helper invocations are handled, repeat the comparison above before
     trusting it.
   - **0005**: look in `pvr_setup_descriptor_mappings` whether `PVR_BUFFER_TYPE_SPILL_INFO` and
     `PVR_BUFFER_TYPE_SCRATCH_INFO` still allocate for every call. Check with `/proc/drmcalls`: request 0x41 must
     not grow with the number of draws.
   - **0006**: look in `pvr_bo.c` whether `pvr_bo_free` still destroys at once and `pvr_bo_suballoc` still caches
     one buffer. Check with `/proc/drmcalls`: request 0x41 a frame should be near zero for a steady scene.
   - **0007**: look in `pvr_arch_cmd_buffer.c` whether `CmdBeginRendering` still calls
     `pvr_arch_render_state_setup` for every render and `pvr_cmd_buffer_free_sub_cmd` still destroys the state
     (upstream's FIXME there asks for a cache: if they wrote one, drop the patch). Check with `/proc/drmcalls`
     before and after a GL run: requests 0x49 and 0x4b (a free list and a render target dataset created) must not
     grow with the frames.
   - **0008**: look in `pvr_pick_modifier` whether a non-zero `pPlaneLayouts[0].offset` is still answered with
     an error that only an assert reads, and in `pvr_BindImageMemory2` whether the offset is used. Check with
     `vpuframe` (`tests/gpu/gl/README.md`): the chroma of a frame is imported at an offset, and a picture with
     wrong colours is this.
   - **0009**: look in `pco_nir.c` whether `pco_nir_lower_null_descriptors` is still run with every kind when
     `nullDescriptor` is on, and in `pvr_arch_descriptor_set.c` whether a null buffer is still written as zeroes
     (if upstream points it at `null_state.zero_bo` themselves, drop the patch). Check with
     `PCO_DEBUG_PRINT=fs,stats gears`: the lit shader is 34 instruction groups with the patch and 64 without.
     **Run Khronos' null-descriptor cases** (`dEQP-VK.robustness.robustness2.*null_descriptor*`), which the
     oracle's list does not hold.
   - **0010**: look in `pvr_arch_cmd_buffer.c` (`pvr_sub_cmd_gfx_per_job_fragment_programs_create_and_upload`) and
     `pvr_arch_mrt.c` (`pvr_arch_load_op_shader_generate`) whether `pvr_usc_eot` and `pvr_uscgen_loadop` are still
     called for every render. **The keys must list everything the two generators read**: read both again and
     compare with `pvr_usc_eot_key` and `pvr_usc_loadop_key`; a field they read that the key lacks gives a render
     another shape's program. Check with gears: 241 frames a second kept, 174 with `PVR_NO_KEPT_PROGRAMS=1`, and
     Khronos' render-pass and attachment-load cases the same both ways.
   - **0014**: look whether upstream has begun to use the `cache` argument of `pvr_graphics_pipeline_compile`; if it
     has, drop the patch. Otherwise **read the compile again from `vk_pipeline_shader_stage_to_nir` to
     `pco_encode_ir`, with every function it calls in `pvr_arch_pipeline.c`, and compare what they read with the
     list at `pvr_graphics_shaders_key`**: a new field of the pipeline's state, of the layout or of the device that
     the compile reads and the key lacks gives one pipeline another's shaders. Do the same for what is read after
     the compile: anything taken from the NIR or from the `pco_shader` there must be stored in
     `struct pvr_compiled_shaders` instead. A new `pco_data` pointer must be copied in `pvr_shader_data_clone` and
     written in `pvr_compiled_stage_serialize`. A new switch in a RIO patch that changes a compiled shader goes into
     `pvr_shaders_key_begin`. Raise `PVR_SHADER_CACHE_VERSION` when what is stored changes. Check with
     `PVR_SHADER_CACHE_STATS=2`: a second run is all hits, and the pictures are the same as with
     `PVR_SHADER_CACHE=0`.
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
