# The GPU test ladder (plan A7, D2)

Small headless Vulkan programs that each prove one more thing about the GPU, run first on mainline Linux
(the oracle, track A) and then on minikern (track D), where each result must match Linux's.

| Test | What it does | Plan |
|---|---|---|
| T1 | Create and destroy an instance and a device | A7.3, D2.1 |
| T2 | Allocate a buffer, map it, write it, read it back | A7.4, D2.2 |
| T3 | Transfer: `vkCmdFillBuffer`, `vkCmdCopyBuffer` | A7.5, D2.3 |
| T4 | Compute shader that doubles an array | A7.6, D2.4 |
| T5 | Offscreen triangle into an image, read back | A7.7, D2.5 |
| T6 | Textured quad with blending | A7.8, D2.6 |
| T7 | Separable Gaussian blur compute at 1920x1080, time in ms | A7.9, D2.7 |

## Running the ladder (plan A7.10)

```sh
bazel run //tests/gpu:run_ladder -- -o "$PWD/ladder.json"      # host
tests/gpu/run_ladder.sh -d <dir with t1_instance..t7_blur> -o ladder.json   # board
RIO_VK_DEVICE=llvmpipe bazel run //tests/gpu:run_ladder         # pick a device
```

Each test writes one JSON line (`test`, `pass`, `skipped`, `checksum`, `ms`, `device`, `detail`).
`run_ladder.sh` collects the lines into `{"pass", "passed", "failed", "skipped", "tests": [...]}`.

- A test that dies without a line is recorded as failed, with its exit status (a SIGSEGV shows as 139).
- The runner's exit status is 0 when every test passed, 1 when one failed, and 77 when none ran
  (no device).
- It is POSIX `sh` only, so the same script runs on the Linux oracle and on minikern.

**Laptop baseline (2026-12-18)**, on Intel UHD 620 and lavapipe:
- 7 of 7 pass on both, and the whole ladder is clean under `VK_LAYER_KHRONOS_validation`.
- T2, T3, T4 and T7 give the same checksum on both drivers. T7's integer blur is bit-exact against a
  CPU reference.
- T5 and T6 are stable per driver, and their checksums differ between drivers, as rasterisers do.

## Shaders (`shaders/`, plan A7.2)

Shaders are written in GLSL (`*.comp`, `*.vert`, `*.frag`). `spirv_header` in `shaders/spirv.bzl`
compiles one with the host's `glslc` (shaderc v2026.1, built on glslang) for Vulkan 1.1, and writes its
SPIR-V words into a header as `static const uint32_t <name>_spv[]` plus `<name>_spv_size` in bytes.
The conversion uses `od` and `awk`, no Python. Because it is a build step, a changed `.glsl`
regenerates its header and nothing generated is committed.

`spirv_test` checks every embedded module:
- the magic number;
- a whole number of words;
- a SPIR-V version a Vulkan 1.1 target accepts (≤ 1.3).

The first shader is T4's `double.comp`.

## The harness (`harness/`, plan A7.1)

`harness/harness.h` is the whole interface.

- **A headless context.** `gh_vk_open` loads `libvulkan.so.1` with `dlopen` and fetches every entry point
  through `vkGetInstanceProcAddr`/`vkGetDeviceProcAddr`. Nothing links `-lvulkan`, and no surface or
  swapchain extension is ever enabled. The instance targets Vulkan 1.1, with no layers and no extensions.
  The first device with a compute queue is used; `RIO_VK_DEVICE=<deviceName substring>` picks another
  (`PowerVR`, `llvmpipe`).
- **Memory and submission.** `gh_buffer_create` makes a host-visible buffer, bound and mapped. It prefers
  coherent memory; for non-coherent memory, `gh_buffer_flush` and `gh_buffer_invalidate` do the right
  thing. `gh_submit_once` records one command buffer, submits it and waits with a timeout. A timeout is
  reported as a hang (`VK_TIMEOUT`), and the objects the GPU may still read are leaked rather than freed.
- **Output.** `gh_ppm_write`/`gh_ppm_save` write binary PPM (P6, alpha dropped).
  `gh_image_checksum` is FNV-1a 64 over the pixels row by row: it ignores row padding, so the same image
  at two pitches has the same checksum. `gh_now_ms` reads the monotonic clock.
- **Scenes.** `gh_scene` is one picture, drawn offscreen and read back: T5, T6 and `show` use it.
- **Entry points.** The ones the ladder uses are listed once, in `GH_INSTANCE_FNS`/`GH_DEVICE_FNS`. A test
  that needs another adds it there.

```sh
bazel test //tests/gpu/harness:output_test           # pure parts, every host
bazel run  //tests/gpu/harness:vk_selftest           # a real driver: fill + read back
RIO_VK_DEVICE=llvmpipe bazel-bin/tests/gpu/harness/vk_selftest
```

`vk_selftest` exits **77** when there is no loader or no matching device: skipped, not passed.

### Where it builds

| Target | How |
|---|---|
| Host (x86-64, glibc) | Bazel, as above: Intel UHD 620 and lavapipe both pass `vk_selftest` (2026-12-18) |
| Board, musl (minikern) | the B1 toolchain, `riscv64-linux-musl-gcc`; Bazel integration is B1.2 |
| Board, glibc (the Linux oracle) | the rootfs's own compiler or a glibc cross toolchain (A1.3) |

The Khronos headers come from `@vulkan_headers` (Vulkan-Headers v1.4.341, Apache-2.0). They are fetched
by Bazel, unmodified, and never copied into this MIT tree.

## Programs that misbehave (plan C8.6, C9.1)

`misbehave/misbehave forever|wild|good`: a compute job that never ends, one whose buffer's memory is freed, and an
honest one. Each then checks that an honest job on a new device works. Not part of the ladder, as `forever` takes
half a minute and keeps other compute jobs waiting. What Linux does is in `refs/linux-oracle/misbehave.txt`.

## A picture on a screen (`show/`, plan E1.1)

`show` draws T5's triangle at the size of `/dev/fb0` and the CPU copies it there; `show -p out.ppm [-g WxH]` writes a
file instead. With `-g 256x256` the file has T5's own pixels. On minikern the screen comes from the boot options
`minikern.hdmi=1920x1080` (HDMI) or `minikern.vfb=1920x1080` (memory only, as `vncd` serves it). Results:
`refs/minikern/2026-12-20-first-picture.txt`. Programs that use the GPU need
`PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1` (Mesa does not call this GPU conformant). Showing the GPU's memory without a copy is plan E2.

## On minikern (plan D)

Boot with `minikern.pvr`. From the laptop, at home or over the VPN:

| What | Command | Result of 2026-12-20 |
|---|---|---|
| T5 and T7 for an hour, with a dump and a power cycle should it hang | `tools/hil/gpu_soak.sh 60` | `refs/minikern/2026-12-20-ladder-soak.txt` |
| Khronos' tests, the cases that Linux ran | `tools/linux/run_cts_minikern.sh .cache/b5/deqp` | `refs/minikern/2026-12-20-deqp.txt` |
