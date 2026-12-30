#!/bin/sh
# rio-image for the board, with the B1 musl toolchain at the board's
# options. The version is the repository's series (version.bzl) and this
# build's time (CLAUDE.md, Rule 28.2). Paint's pen and check sums and the
# picture viewer's view are compiled in from their own directories.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
series=$(sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' "$root/version.bzl")
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -DRIO_VERSION="\"$series\"" -DRIO_BUILD="$(date +%s)" \
    -I"$here/src" -I"$ui/apps/paint/src" -I"$ui/apps/pictures/src" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -o "$out/rio-image" "$here"/src/*.c "$ui/apps/paint/src/draw.c" "$ui/apps/paint/src/png.c" \
    "$ui/apps/pictures/src/view.c" "$ui/libui/src/ui.c" "$ui/libui/src/ui_menu.c" "$ui/libui/src/ui_popup.c" \
    "$ui"/canvas/src/*.c -lm
echo "$out/rio-image"
