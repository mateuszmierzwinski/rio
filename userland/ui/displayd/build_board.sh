#!/bin/sh
# displayd for the board, with the B1 musl toolchain at the board's options.
# The Wayland side (E4.8) links RIO's port of libwayland's server and libffi
# from the B5 staging tree (tools/toolchain/build_media_musl.sh builds it).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
wl=$root/third_party/c/wayland
staging=$root/.cache/b5/staging
cc="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc"
sh "$wl/build_board.sh" "$out/wl" server
# The accelerant (plan E2.16): its renderer and the GPU ladder's harness it
# renders on, compiled here with their own warnings; its shaders are compiled
# to SPIR-V headers by Bazel on the host (glslc). The renderer opens the
# Vulkan loader at run time, so displayd is linked dynamically since
# 2026-12-26: it needs the board's /lib/ld-musl-riscv64.so.1 and nothing
# else to start, and libvulkan only when it is asked to compose on the GPU.
accel=$root/userland/ui/accel
harness=$root/tests/gpu/harness
(cd "$root" && bazel build //userland/ui/accel:accel_vert //userland/ui/accel:accel_frag //userland/ui/accel:accel_layer_frag \
    //userland/ui/accel:accel_glass_frag //userland/ui/accel:accel_glass_solid_frag \
    //userland/ui/accel:accel_solid_frag //userland/ui/accel:accel_solid_picture_frag > /dev/null 2>&1) ||
    { echo "build_board: the accelerant's shaders did not build" >&2; exit 1; }
mkdir -p "$out/accel"
for f in "$harness"/output.c "$harness"/result.c "$harness"/vk_*.c "$accel"/src/accel_vk.c "$accel"/src/drawlist.c \
    "$accel"/src/fromlist.c; do
    case "$f" in */vk_selftest.c) continue ;; esac
    "$cc" -c -std=gnu11 -O3 -mcpu=sifive-u74 -Wall -Wextra -Werror -Wno-unused-parameter \
        -I"$harness" -I"$accel/src" -I"$root/userland/ui/canvas/src" -I"$root/bazel-bin" -I"$staging/usr/include" \
        -o "$out/accel/$(basename "$f" .c).o" "$f"
done
"$cc" -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$root/third_party/c/stb" -I"$root/userland/ui/canvas/src" \
    -I"$root/userland/ui/protocol" -I"$root/userland/ui/apps/settings/src" -I"$root/userland/soundd/src" -I"$root/kernel/src" -I"$wl/src" -I"$wl/generated" -I"$accel/src" -o "$out/displayd" \
    "$here"/src/*.c "$root"/userland/ui/protocol/desktop_settings.c "$root"/userland/ui/protocol/shortcut.c "$root"/userland/ui/protocol/pads.c "$root"/userland/ui/protocol/btstatus.c "$root"/userland/ui/apps/settings/src/mixer.c "$root"/userland/ui/apps/settings/src/wifistat.c "$root"/kernel/src/core/bootlogo.c "$root"/kernel/src/core/bootlogo_art.c "$root"/kernel/src/core/bootlogo_words.c "$root"/userland/ui/canvas/src/*.c "$out"/wl/*.o "$out"/accel/*.o "$staging/usr/lib/libffi.a" -lm -ldl
echo "$out/displayd"
