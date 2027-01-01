#!/bin/sh
# rio-settings for the board, with the B1 musl toolchain at the board's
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
    -I"$root/third_party/c/stb" -I"$root/userland/soundd/src" -I"$root/userland/gpio/src" -I"$ui/apps/paint/src" -o "$out/rio-settings" "$here"/src/*.c "$root/userland/gpio/src/riogpio.c" "$ui/apps/paint/src/png.c" "$ui/libui/src/ui.c" \
    "$ui/protocol/desktop_settings.c" "$ui/protocol/pads.c" "$ui/protocol/btstatus.c" "$root/userland/soundd/src/usbin.c" "$root/userland/soundd/src/effect_params.c" "$ui"/canvas/src/*.c -lm
echo "$out/rio-settings"
