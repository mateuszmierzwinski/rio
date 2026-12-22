#!/bin/sh
# Builds RIO's libpulse for the board with the B1 musl toolchain (plan E3.4).
#
#   build_board.sh [out]             libpulse.a and the two test players
#   build_board.sh -stage <root>     also libpulse.so.0 and libpulse-simple.so.0,
#                                    their headers and pkg-config files, into the
#                                    root (the media stack builds against them)
#
# libpulse.so.0 exports PulseAudio's names only, under its version node
# (libpulse.map); libpulse-simple.so.0 holds no code of its own (the simple API
# lives in libpulse) and is there for programs that link -lpulse-simple.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
soundd=$(cd "$here/.." && pwd)
root=$(cd "$soundd/../.." && pwd)
stage=""
if [ "${1:-}" = "-stage" ]; then
    stage=$2
    shift 2
fi
out=${1:-$here/out}
tc=$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl
cflags="-std=gnu11 -O2 -mcpu=sifive-u74 -fPIC -Wall -Wextra -Werror -D_GNU_SOURCE -I$here/include -I$here/src -I$soundd/src"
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
[ -n "$stage" ] || exit 0

# pc <name> <libs>: a pkg-config file at the API level the headers declare.
pc() {
    cat > "$stage/usr/lib/pkgconfig/$1.pc" <<PC
prefix=/usr
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: $1
Description: RIO's libpulse: PulseAudio's client API onto soundd (plan E3.4)
Version: 17.0
Libs: $2
Cflags: -I\${includedir} -D_REENTRANT
PC
}

mkdir -p "$stage/usr/lib/pkgconfig" "$stage/usr/include/pulse"
"$tc-gcc" -shared -o "$stage/usr/lib/libpulse.so.0" -Wl,-soname,libpulse.so.0 \
    -Wl,--version-script="$here/libpulse.map" "$out"/obj/*.o -lm -lpthread
echo 'void rio_pulse_simple_is_in_libpulse(void) {}' | "$tc-gcc" -fPIC -x c -c - -o "$out/simple_stub.o"
"$tc-gcc" -shared -o "$stage/usr/lib/libpulse-simple.so.0" -Wl,-soname,libpulse-simple.so.0 \
    -Wl,--no-as-needed "$out/simple_stub.o" -L"$stage/usr/lib" -l:libpulse.so.0
ln -sf libpulse.so.0 "$stage/usr/lib/libpulse.so"
ln -sf libpulse-simple.so.0 "$stage/usr/lib/libpulse-simple.so"
cp "$here"/include/pulse/*.h "$stage/usr/include/pulse/"
pc libpulse "-L\${libdir} -lpulse"
pc libpulse-simple "-L\${libdir} -lpulse-simple -lpulse"
echo "$stage/usr/lib/libpulse.so.0 $stage/usr/lib/libpulse-simple.so.0"
