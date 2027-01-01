#!/bin/sh
# rio-riskybirds for the board, with the B1 musl toolchain at the board's
# options. The version is the repository's series (version.bzl) and this
# build's time (CLAUDE.md, Rule 28.2). The seeded source of chance and the
# score file are Kulki's, until a shared games kit owns them.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
kulki=$here/../kulki/src
series=$(sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' "$root/version.bzl")
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -DRIO_VERSION="\"$series\"" -DRIO_BUILD="$(date +%s)" \
    -I"$here/src" -I"$kulki" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -o "$out/rio-riskybirds" "$here"/src/*.c "$kulki/dice.c" "$kulki/scorefile.c" \
    "$ui/protocol/pads.c" "$ui/libui/src/ui.c" "$ui/libui/src/ui_menu.c" "$ui/libui/src/ui_popup.c" \
    "$ui"/canvas/src/*.c -lm
echo "$out/rio-riskybirds"
