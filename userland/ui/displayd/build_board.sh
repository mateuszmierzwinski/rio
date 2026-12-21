#!/bin/sh
# displayd for the board, with the B1 musl toolchain at the board's options.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$root/third_party/c/stb" -I"$root/userland/ui/canvas/src" -I"$root/userland/ui/protocol" -o "$out/displayd" \
    "$here"/src/*.c "$root"/userland/ui/canvas/src/*.c -lm
echo "$out/displayd"
