#!/bin/sh
# rio-music for the board, with the B1 musl toolchain at the board's options.
# Dynamic, as rio-video is: it links the system's FFmpeg, the Alpine
# libraries the board keeps in /opt/alpine/lib (their headers and link-time
# copies are the Firefox port's sysroot, .cache/ports/alpine/root, with
# ffmpeg-dev). The sound server's stream client and the Sound Recorder's
# spectrum are compiled in as they are. The version is the repository's
# series (version.bzl) and this build's time (CLAUDE.md, Rule 28.2).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
# FFmpeg is the system's own: the build VLC and mpv use on the board
# (tools/toolchain/build_media_musl.sh into .cache/b5/staging, in /usr/lib
# there). Alpine's older one is not on the board.
sys=$root/.cache/b5/staging
soundd=$root/userland/soundd/src
recorder=$ui/apps/recorder/src
series=$(sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' "$root/version.bzl")
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -DRIO_VERSION="\"$series\"" -DRIO_BUILD="$(date +%s)" \
    -I"$here/src" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -I"$soundd" -I"$recorder" -isystem "$sys/usr/include" \
    -o "$out/rio-music" "$here"/src/*.c "$soundd/stream_client.c" "$recorder/wave.c" \
    "$ui/libui/src/ui.c" "$ui/libui/src/ui_menu.c" "$ui"/canvas/src/*.c \
    -L"$sys/usr/lib" -Wl,-rpath-link,"$sys/usr/lib" -Wl,-rpath-link,"$sys/lib" -Wl,-rpath,/usr/lib \
    -lavformat -lavcodec -lswresample -lavutil -lpthread -lm
echo "$out/rio-music"
