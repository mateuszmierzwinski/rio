# Pinned versions

Every component the GPU bring-up depends on, with the exact version and a hash, and the reason it was
chosen. Changing a pin is a new line in the component's history (never an edit of the old one), and the
CSV row that caused it names it in `evidence`. Track B must use the same Mesa commit as track A (A6.1).

## Kernel (Linux oracle, plan A1.1)

| Field | Value |
|---|---|
| Version | _not chosen yet_ |
| Source / tag | |
| Commit hash | |
| Config | (A1.2: `CONFIG_DRM_POWERVR=m`, `DEBUG_FS`, `FTRACE`, `FUNCTION_TRACER`, `DYNAMIC_DEBUG`) |
| Reason | |

## Mesa (plan A6.1; B5.4 uses the same commit)

| Field | Value |
|---|---|
| Version | _not chosen yet_ (>= 25.3) |
| Commit hash | |
| Build options | `-Dvulkan-drivers=imagination` (older trees: `imagination-experimental`) |
| Reason | |

## libdrm, Vulkan-Loader, Vulkan-Tools (plan A6.2, B5.2–B5.5)

| Component | Version | Commit hash |
|---|---|---|
| libdrm | | |
| Vulkan-Loader | | |
| Vulkan-Tools | | |

## Firmware (plan A4.1)

Stored outside the MIT tree (`firmware/`, gitignored), with its LICENCE/WHENCE.

| Field | Value |
|---|---|
| File | `powervr/rogue_36.50.54.182_v1.fw` |
| Source | https://gitlab.freedesktop.org/imagination/linux-firmware (branch `powervr`) |
| Source commit | |
| sha256 | |

## Toolchain (plan B1.1)

| Component | Version | Hash |
|---|---|---|
| musl-cross-make | | |
| GCC (C, C++) | | |
| binutils | | |
| musl | | |
| Kernel toolchain (clang / lld, host) | clang 22 / ld.lld 22 (Fedora 44 laptop); clang 21 / ld.lld-19 (Fedora 43 workstation) | host packages |
| Go SDK (Bazel, `MODULE.bazel`) | 1.27.5 | downloaded by rules_go |
