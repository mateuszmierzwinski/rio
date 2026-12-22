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
[ -f "$staging/usr/lib/libffi.a" ] || { echo "build_board: no libffi in $staging: run tools/toolchain/build_media_musl.sh" >&2; exit 1; }
mkdir -p "$out/wl"
for f in connection.c rio-transport.c wayland-os.c wayland-util.c wayland-server.c event-loop.c wayland-shm.c; do
    "$cc" -std=gnu11 -O2 -mcpu=sifive-u74 -fvisibility=hidden -Wno-unused-parameter -I"$wl" -I"$wl/src" \
        -I"$wl/generated" -I"$staging/usr/include" -c "$wl/src/$f" -o "$out/wl/${f%.c}.o"
done
for f in wayland-protocol.c xdg-shell-protocol.c; do
    "$cc" -std=gnu11 -O2 -mcpu=sifive-u74 -I"$wl/src" -c "$wl/generated/$f" -o "$out/wl/${f%.c}.o"
done
"$cc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$root/third_party/c/stb" -I"$root/userland/ui/canvas/src" \
    -I"$root/userland/ui/protocol" -I"$wl/src" -I"$wl/generated" -o "$out/displayd" \
    "$here"/src/*.c "$root"/userland/ui/canvas/src/*.c "$out"/wl/*.o "$staging/usr/lib/libffi.a" -lm
echo "$out/displayd"
