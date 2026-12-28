#!/bin/sh
# listdemo for the board (plan E2.17): the renderer, the ladder's harness it
# renders on, the canvas and the list, with the B1 musl toolchain. The
# shaders come from Bazel on the host, as displayd's do.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
harness=$root/tests/gpu/harness
canvas=$root/userland/ui/canvas/src
cc="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc"
(cd "$root" && bazel build //userland/ui/accel:accel_vert //userland/ui/accel:accel_frag //userland/ui/accel:accel_layer_frag \
    //userland/ui/accel:accel_glass_frag //userland/ui/accel:accel_glass_solid_frag \
    //userland/ui/accel:accel_solid_frag //userland/ui/accel:accel_solid_picture_frag > /dev/null 2>&1) ||
    { echo "build_listdemo: the accelerant's shaders did not build" >&2; exit 1; }
mkdir -p "$out"
srcs=""
for f in "$harness"/output.c "$harness"/result.c "$harness"/vk_*.c; do
    case "$f" in */vk_selftest.c) continue ;; esac
    srcs="$srcs $f"
done
"$cc" -std=gnu11 -O3 -mcpu=sifive-u74 -Wall -Wextra -Werror -Wno-unused-parameter \
    -I"$harness" -I"$here/src" -I"$canvas" -I"$root/third_party/c/stb" -I"$root/bazel-bin" \
    -I"$root/.cache/b5/staging/usr/include" -o "$out/listdemo" \
    "$here"/src/listdemo_main.c "$here"/src/accel_vk.c "$here"/src/drawlist.c "$here"/src/fromlist.c \
    "$canvas"/*.c $srcs -lm -ldl
echo "$out/listdemo"
