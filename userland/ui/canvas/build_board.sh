#!/bin/sh
# canvas_bench for the board, with the B1 musl toolchain at the board's options.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${1:-$here/out}
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$root/third_party/c/stb" -o "$out/canvas_bench" "$here"/src/*.c "$here/test/canvas_bench.c" -lm
echo "$out/canvas_bench"
