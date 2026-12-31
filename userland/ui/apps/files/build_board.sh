#!/bin/sh
# rio-files for the board, with the B1 musl toolchain at the board's options.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -o "$out/rio-files" "$here"/src/*.c "$ui/libui/src/ui.c" "$ui/libui/src/ui_popup.c" "$ui/protocol/clipboard.c" "$ui/protocol/shortcut.c" "$ui"/canvas/src/*.c -lm
echo "$out/rio-files"
