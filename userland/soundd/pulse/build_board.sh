#!/bin/sh
# Builds RIO's libpulse for the board with the B1 musl toolchain (plan E3.4):
# libpulse.a, and the two test players linked against it. Out: $1 (default ./out).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
soundd=$(cd "$here/.." && pwd)
root=$(cd "$soundd/../.." && pwd)
out=${1:-$here/out}
tc=$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl
cflags="-std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -D_GNU_SOURCE -I$here/include -I$here/src -I$soundd/src"
mkdir -p "$out/obj"
for f in "$here"/src/*.c "$soundd/src/stream_client.c"; do
    "$tc-gcc" $cflags -c "$f" -o "$out/obj/$(basename "$f" .c).o"
done
rm -f "$out/libpulse.a"
"$tc-ar" rcs "$out/libpulse.a" "$out"/obj/*.o
for prog in pulseplay pulseasync; do
    "$tc-gcc" $cflags -static -o "$out/$prog" "$here/test/$prog.c" "$out/libpulse.a" -lm -lpthread
done
echo "$out/libpulse.a $out/pulseplay $out/pulseasync"
