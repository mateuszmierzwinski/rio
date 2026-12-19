# powervr — provenance

| | |
|---|---|
| Upstream | Linux **7.3.9**, `drivers/gpu/drm/imagination/` (the tarball of `tools/linux/build_linux.sh`) |
| Vendored | 2026-12-19, plan C2.1 and C4 |
| License | Each file says `GPL-2.0-only OR MIT`; RIO takes them under **MIT** (`LICENSE.MIT`). Copyright (c) 2023, 2026 Imagination Technologies Ltd. |
| Used by | `kernel/src/drivers/pvr`, minikern's GPU driver |

- **`imagination/`**: unchanged copies. They say what the hardware and its firmware expect, down to the byte, so
  `diff` against a newer Linux shows what moved. Nothing here is edited; a change is a new import.
- **`compat/`**: RIO's own. The few Linux types and macros that those files use, and the part of `struct pvr_device`
  that `pvr_device_info.c` and `pvr_stream.c` use. No Linux code.

Checked: every file in `imagination/` has the line `SPDX-License-Identifier: GPL-2.0-only OR MIT`
(`//third_party/c/powervr:license_test`).
