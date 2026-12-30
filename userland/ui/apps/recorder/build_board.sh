#!/bin/sh
# rio-recorder for the board, with the B1 musl toolchain at the board's
# options. The version is the repository's series (version.bzl) and this
# build's time (CLAUDE.md, Rule 28.2).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
ui=$root/userland/ui
series=$(sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' "$root/version.bzl")
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -DRIO_VERSION="\"$series\"" -DRIO_BUILD="$(date +%s)" \
    -I"$here/src" -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" \
    -I"$root/third_party/c/stb" -I"$root/userland/soundd/src" -I"$root/userland/ui/apps/settings/src" -o "$out/rio-recorder" "$here"/src/*.c "$root/userland/soundd/src/stream_client.c" "$root/userland/soundd/src/usbin.c" "$root/userland/ui/apps/settings/src/soundout.c" "$root/userland/ui/apps/settings/src/soundapply.c" "$ui/libui/src/ui.c" "$ui/libui/src/ui_menu.c" \
    "$ui"/canvas/src/*.c -lm
echo "$out/rio-recorder"
