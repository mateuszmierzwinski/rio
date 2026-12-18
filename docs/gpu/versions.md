# Pinned versions

Every component the GPU bring-up depends on, with the exact version, a hash, and the reason it was
chosen. Changing a pin adds a dated line to the component's **History**; the old line is never edited.
The CSV row that made the change names it in `evidence`. Track B must use the same Mesa commit as track A
(A6.1, B5.4).

## Kernel (Linux oracle, plan A1.1)

| Field | Value |
|---|---|
| Version | **Linux 7.3.9** (stable, released 2026-12-14) |
| Source | https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.3.9.tar.xz (+ `.tar.sign`) |
| Tag / commit | `v7.3.9`: tag object `a4f8e73382b6758ab356bb445ba5c7a509889f1b` → commit `d88db0afbbce4f1e9d73fcd16ec4ed872b6a5bc5` (stable tree) |
| Config | A1.2: `CONFIG_DRM_POWERVR=m`, `DEBUG_FS`, `FTRACE`, `FUNCTION_TRACER`, `DYNAMIC_DEBUG`; and, per the working bring-up, `CONFIG_RISCV_NONSTANDARD_CACHE_OPS=y` (the SiFive L2 maintenance hook) and `CMA` |
| Boot parameter | `powervr.exp_hw_support=1`: 7.3.9's support table does not list 36.50.54.182, so without it probe fails `-ENODEV` (A3.1) |

**Reason:**
- It is the newest non-rc kernel; 7.4 is at rc7.
- It contains `drivers/gpu/drm/imagination`, the JH7110 and VisionFive 2 device trees, the
  `exp_hw_support` gate and the `gpuid` override.
- The only public working BXE-4-32 bring-up (domibel) is based on v7.3-rc5, so its fixes apply to
  7.3.y with the fewest conflicts.

Checked 2026-12-18 against kernel.org `releases.json` and `git ls-remote`
(`docs/gpu/research/2026-12-18-track-a.md` §A1.1).

**History:** 2026-12-18 pinned 7.3.9.

## Mesa (plan A6.1; B5.4 uses the same commit)

| Field | Value |
|---|---|
| Version | **Mesa 26.3.2** (2026-12-09) |
| Commit | `959338a325b2ef29977b68cd67fd34df39a97093` (tag object `836d3e166a4ca671463fb12fd4d1370e68032863`) |
| Build options | `-Dvulkan-drivers=imagination` (no `imagination-experimental` in this release); for Zink later `-Dgallium-drivers=zink` |
| Run time | `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1`: BXE-4-32 is not on Mesa's conformant list. Device selection is by DRM driver name `powervr` on a platform render node; no compatible list, so no StarFive entry is needed |

**Reason:**
- It is the latest stable release, which is ≥ 25.3 as the plan requires.
- It carries `device_info/bxe-4-32.h` (`36.50.54.182`).
- It is close to the 26.3.0-rc1 that the working bring-up used.

**History:** 2026-12-18 pinned 26.3.2.

## libdrm, Vulkan-Loader, Vulkan-Tools, Vulkan-Headers (plan A6.2, A7, B5.2–B5.5)

| Component | Version | Commit / hash | Used by |
|---|---|---|---|
| Vulkan-Headers | v1.4.341 | tarball sha256 `8876aad926b2e72bdefddc34885472d5332e2d20aa3ed57313466f0bc982cf3f` | `@vulkan_headers` (MODULE.bazel), the A7 harness; matches the laptop's loader 1.4.341 |
| libdrm | 2.4.134 | tarball sha256 `ac5e74d157830eb8bee44c6a6bf3ad49774ef0dd2a72bdad74a8f20308b52a95`; PGP-signed by Simon Ser (`34FF 9526 CFEF 0E97 A340 E2E4 0FDE 7BE0 E88F 5E48`), checked | the oracle rootfs (`/usr/local`), core only (every vendor driver off) |
| Vulkan-Loader | v1.4.341 | tarball sha256 `9a8c6f1aace4a03641429a09bc823073f2375abf2d62ac5a4d38c46e732b2d85` | the oracle rootfs, WSI off. **No riscv64 assembly** in this loader: functions it does not know (newer than v1.4.341) cannot be dispatched, a limit to check if Mesa 26.3.2 exposes such an extension |
| Vulkan-Tools | v1.4.341 | tarball sha256 `a7d94a95e8c4b4331ab291638b16d1ce622cee9a1e65389790af3d3fbe2f98b7` | the oracle rootfs: `vulkaninfo` only (WSI, cube and mock ICD off); it `dlopen`s `/usr/local/lib/libvulkan.so.1` |

**History:** 2026-12-18 Vulkan-Headers v1.4.341 (A7.1); libdrm 2.4.134, Vulkan-Loader and Vulkan-Tools v1.4.341 (A6.2), built natively on the board by `tools/linux/build_oracle_userland.sh`.

## Firmware (plan A4.1)

Stored outside the MIT tree, in `firmware/` (gitignored), with `LICENSE.powervr` and the upstream
`WHENCE`. Fetched and verified by `tools/firmware/fetch_powervr.sh`.

| Field | Value |
|---|---|
| File | `powervr/rogue_36.50.54.182_v1.fw` (131,072 bytes; ELF32 LE, `e_machine` 8 = MIPS) |
| Source | https://gitlab.freedesktop.org/imagination/linux-firmware, branch `powervr` |
| Source commit | `8a58f81883f7be458daa34e418cc4079f995b279` (2026-04-15, "Update to version 1.1.OS@6976702"; the branch head on 2026-12-18) |
| WHENCE version | `1.1.OS@6976702` |
| sha256 | `59127d3a02e48876310a520b7dc355f7430d3748d2940caaa33f39237d517abb` |
| Licence | `LICENSE.powervr`, "Redistributable" (sha256 `1c9aa6bd6703a7ce1cdb879542fa1d8aca115a327bd819b193c971de9c53f402`) |

Upstream linux-firmware (git.kernel.org) does not carry this core's image.

**History:** 2026-12-18 pinned 8a58f818.

## Toolchain (plan B1.1)

Built by `tools/toolchain/build_musl_cross.sh` into `.cache/toolchains/riscv64-linux-musl/`, where
`BUILDINFO` records the pins.

| Component | Version | Hash |
|---|---|---|
| musl-cross-make | master 2026-12-09 | commit `33ed1915d66485ac9a5efd5995410bca6cd8ff26` (includes the musl CVE-2026-40200/-6042/-107891 patches) |
| GCC (C, C++) | 15.1.0 | sha1 per musl-cross-make `hashes/` |
| binutils | 2.44 | sha1 per `hashes/` |
| musl | 1.2.6 | sha1 per `hashes/` |
| Linux UAPI headers | 6.15.7 | sha1 per `hashes/` |
| gmp / mpc / mpfr | 6.3.0 / 1.3.1 / 4.2.2 | sha1 per `hashes/` |
| Kernel toolchain (host clang / lld) | clang 22 / ld.lld 22 (Fedora 44 laptop); clang 21 / ld.lld-19 (Fedora 43 workstation) | host packages |
| Go SDK (Bazel, `MODULE.bazel`) | 1.27.5 | downloaded by rules_go; run natively via `tools/go/go` |

**History:** 2026-12-18 pinned as above (B1.1).
