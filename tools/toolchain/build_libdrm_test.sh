#!/usr/bin/env bash
# build_libdrm_test.sh <output>: tests/userland/libdrm, dynamic, against the
# libdrm that build_userland_musl.sh cross-built into .cache/b5/staging. Not a
# Bazel target: that library is meson's, outside the workspace.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
staging="$root/.cache/b5/staging/usr"
exec "$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -std=gnu11 -O2 -Wall -Wextra -Werror \
    -I"$root" -isystem "$staging/include" -isystem "$staging/include/libdrm" \
    -o "$1" "$root/tests/userland/libdrm/libdrm_test.c" \
    -L"$staging/lib" -ldrm
