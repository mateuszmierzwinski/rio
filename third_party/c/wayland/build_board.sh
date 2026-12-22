#!/bin/sh
# RIO's libwayland compiled for the board, with the B1 musl toolchain at the
# board's options: build_board.sh <out> server|client puts that side's objects
# (the wire, the transport on ports, the generated protocol code) in <out>.
# The board builds of displayd (server) and simple-shm (client) link them with
# libffi from the B5 staging tree (tools/toolchain/build_media_musl.sh).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=$1
side=$2
staging=$root/.cache/b5/staging
cc="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc"
[ -f "$staging/usr/lib/libffi.a" ] || { echo "build_board: no libffi in $staging: run tools/toolchain/build_media_musl.sh" >&2; exit 1; }
case $side in
server) own="wayland-server.c event-loop.c wayland-shm.c" ;;
client) own="wayland-client.c" ;;
*) echo "build_board: server or client, not $side" >&2; exit 2 ;;
esac
mkdir -p "$out"
for f in connection.c rio-port.c rio-transport.c wayland-os.c wayland-util.c $own; do
    "$cc" -std=gnu11 -O2 -mcpu=sifive-u74 -fvisibility=hidden -Wno-unused-parameter -I"$here" -I"$here/src" \
        -I"$here/generated" -I"$staging/usr/include" -c "$here/src/$f" -o "$out/${f%.c}.o"
done
for f in wayland-protocol.c xdg-shell-protocol.c xdg-decoration-unstable-v1-protocol.c; do
    "$cc" -std=gnu11 -O2 -mcpu=sifive-u74 -I"$here/src" -c "$here/generated/$f" -o "$out/${f%.c}.o"
done
