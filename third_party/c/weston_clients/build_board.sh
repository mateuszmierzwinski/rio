#!/bin/sh
# weston's simple-shm, unmodified, for the board (plan E4.8): linked with RIO's
# libwayland client on ports (../wayland/build_board.sh) and libffi from the B5
# staging tree. Out: $1 (default ./out).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
wl=$root/third_party/c/wayland
staging=$root/.cache/b5/staging
cc="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc"
sh "$wl/build_board.sh" "$out/wl" client
"$cc" -static -std=gnu11 -O2 -mcpu=sifive-u74 -Wno-unused-parameter -I"$here" -I"$here/include" \
    -I"$wl/src" -I"$wl/generated" -o "$out/simple-shm" "$here/clients/simple-shm.c" "$here/shared/os-compatibility.c" \
    "$out"/wl/*.o "$staging/usr/lib/libffi.a"
echo "$out/simple-shm"
