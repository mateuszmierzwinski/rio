#!/bin/sh
# rio-video for the board, with the B1 musl toolchain at the board's options.
# Dynamic: it links the system's FFmpeg, the Alpine libraries the board keeps
# in /opt/alpine/lib (their headers and link-time copies are the Firefox
# port's sysroot, .cache/ports/alpine/root, with ffmpeg-dev added). RIO's
# libpulse is linked in from userland/soundd/pulse/out (its build_board.sh).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
sys=$root/.cache/ports/alpine/root
pulse=$root/userland/soundd/pulse
mkdir -p "$out"
[ -f "$pulse/out/libpulse.a" ] || sh "$pulse/build_board.sh" > /dev/null
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -I"$pulse/include" -isystem "$sys/usr/include" \
    -o "$out/rio-video" "$here"/src/*.c "$ui/libui/src/ui.c" "$ui"/canvas/src/*.c "$pulse/out/libpulse.a" \
    -L"$sys/usr/lib" -Wl,-rpath-link,"$sys/usr/lib" -Wl,-rpath-link,"$sys/lib" -Wl,-rpath,/opt/alpine/lib \
    -lavformat -lavcodec -lswscale -lswresample -lavutil -lpthread -lm
echo "$out/rio-video"
