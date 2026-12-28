#!/bin/sh
# flipdemo for the board (plan E2.15): the display card's two buffers drawn by the accelerant and
# flipped. Built as accel's listdemo is; the shaders come from Bazel on the host.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
accel=$root/userland/ui/accel
harness=$root/tests/gpu/harness
cc="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc"
(cd "$root" && bazel build //userland/ui/accel:accel_vert //userland/ui/accel:accel_frag //userland/ui/accel:accel_layer_frag \
    //userland/ui/accel:accel_glass_frag //userland/ui/accel:accel_glass_solid_frag \
    //userland/ui/accel:accel_solid_frag //userland/ui/accel:accel_solid_picture_frag > /dev/null 2>&1) ||
    { echo "build_flipdemo: the accelerant's shaders did not build" >&2; exit 1; }
mkdir -p "$out"
srcs=""
for f in "$harness"/output.c "$harness"/result.c "$harness"/vk_*.c; do
    case "$f" in */vk_selftest.c) continue ;; esac
    srcs="$srcs $f"
done
"$cc" -std=gnu11 -O3 -mcpu=sifive-u74 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I"$harness" -I"$here/src" -I"$accel/src" -I"$root/bazel-bin" \
    -I"$root/.cache/b5/staging/usr/include" -o "$out/flipdemo" \
    "$here"/demo/flipdemo_main.c "$here"/src/flip.c "$accel"/src/accel_vk.c "$accel"/src/drawlist.c \
    $srcs -lm -ldl
echo "$out/flipdemo"
