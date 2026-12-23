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
"$cc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$root/third_party/c/stb" -I"$root/userland/ui/canvas/src" \
    -I"$root/userland/ui/protocol" -I"$root/kernel/src" -I"$wl/src" -I"$wl/generated" -o "$out/displayd" \
    "$here"/src/*.c "$root"/userland/ui/protocol/desktop_settings.c "$root"/kernel/src/core/bootlogo.c "$root"/kernel/src/core/bootlogo_art.c "$root"/kernel/src/core/bootlogo_words.c "$root"/userland/ui/canvas/src/*.c "$out"/wl/*.o "$staging/usr/lib/libffi.a" -lm
echo "$out/displayd"
