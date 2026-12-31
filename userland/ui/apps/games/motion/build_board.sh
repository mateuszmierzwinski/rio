#!/bin/sh
# motion-bench for the board, with the B1 musl toolchain at the board's
# options: what one picture costs the kit there, with no camera (the
# pictures are made in code). The kit itself is not a program: each game
# that uses it compiles it in (see ../leafleap/build_board.sh).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
out=${1:-$here/out}
mkdir -p "$out"
"$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 \
    -Wall -Wextra -Werror -I"$here/src" -I"$here/test" -o "$out/motion-bench" \
    "$here/test/motion_bench.c" "$here/test/stage.c" "$here/src/motion.c" "$here/src/motion_luma.c"
echo "$out/motion-bench"
