#!/bin/sh
# rio-vlc for the board, with the B1 musl toolchain at the board's options.
# Dynamic: it links VLC's own libvlc (LGPL, through its public interface)
# and Mesa's EGL and GLES (/opt/rio/gl/lib),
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
gl=$root/.cache/b5/mesa-gl-stage
cc=$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc
# The player: the window is rio_window's (pictures the GPU draws), the context and the unit's frames are
# tests/gpu/gl's (glbench.h, vpugl.h), the bar is canvas's.
"$cc" -std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -I"$here/src" -I"$ui/canvas/src" -I"$ui/libui/src" -I"$ui/protocol" \
    -I"$ui/firefox/src" -I"$root/tests/gpu/gl" -I"$root/third_party/c/stb" -isystem "$vlc/usr/include" \
    -isystem "$gl/usr/include" -o "$out/rio-vlc" "$here"/src/*.c "$ui/firefox/src/rio_window.c" "$ui/libui/src/ui_menu.c" "$ui"/canvas/src/*.c \
    -L"$vlc/usr/lib" -L"$gl/usr/lib" -Wl,-rpath,/opt/rio/gl/lib -Wl,-rpath-link,"$vlc/usr/lib" \
    -Wl,-rpath-link,"$gl/usr/lib" -Wl,-rpath-link,"$root/.cache/b5/staging/usr/lib" -Wl,-z,stack-size=2097152 \
    -lvlc -lEGL -lGLESv2 -lpthread -lm
# VLC's decoder module for the video unit: /usr/lib/vlc/plugins/codec/ on the board.
"$cc" -std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -Wno-unused-parameter -fPIC -shared -D__PLUGIN__ \
    -D_FILE_OFFSET_BITS=64 -D_REENTRANT -I"$here/src" -isystem "$vlc/usr/include/vlc/plugins" \
    -o "$out/librio_vpu_plugin.so" "$here/plugin/rio_vpu.c" -L"$vlc/usr/lib" -lvlccore
echo "$out/rio-vlc"
