#!/bin/sh
# rio-padd for the board, with the B1 musl toolchain at the board's options.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O2 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$root/userland/ui/protocol" \
    -o "$out/rio-padd" "$here"/src/*.c "$root/userland/ui/protocol/pads.c"
echo "$out/rio-padd"
