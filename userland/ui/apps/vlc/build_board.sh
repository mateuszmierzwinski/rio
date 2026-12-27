#!/bin/sh
# rio-vlc for the board, with the B1 musl toolchain at the board's options.
# Dynamic: it links VLC's own libvlc (LGPL, through its public interface),
# built from source into .cache/b5/vlc-stage by
# tools/toolchain/build_media_musl.sh and installed on the board in /usr/lib
# with its plugins in /usr/lib/vlc/plugins.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
vlc=$root/.cache/b5/vlc-stage
[ -f "$vlc/usr/lib/libvlc.so" ] || { echo "no libvlc in $vlc: run tools/toolchain/build_media_musl.sh" >&2; exit 1; }
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -std=gnu11 -O2 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -isystem "$vlc/usr/include" \
    -o "$out/rio-vlc" "$here"/src/*.c "$ui/libui/src/ui.c" "$ui"/canvas/src/*.c \
    -L"$vlc/usr/lib" -Wl,-rpath-link,"$vlc/usr/lib" -lvlc -lpthread -lm
echo "$out/rio-vlc"
