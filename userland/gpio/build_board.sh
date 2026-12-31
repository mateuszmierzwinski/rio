#!/bin/sh
# `gpio` and libriogpio.a for the board, with the B1 musl toolchain at the
# board's options.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=${1:-$here/out}
tools=$root/.cache/toolchains/riscv64-linux-musl/bin
mkdir -p "$out"
"$tools/riscv64-linux-musl-gcc" -std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -I"$here/src" \
    -c "$here/src/riogpio.c" -o "$out/riogpio.o"
"$tools/riscv64-linux-musl-gcc" -std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -I"$here/src" \
    -c "$here/src/listen.c" -o "$out/listen.o"
"$tools/riscv64-linux-musl-ar" rcs "$out/libriogpio.a" "$out/riogpio.o" "$out/listen.o"
"$tools/riscv64-linux-musl-gcc" -static -std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -I"$here/src" \
    -o "$out/gpio" "$here/src/gpio_main.c" "$out/libriogpio.a"
echo "$out/gpio"
