#!/bin/sh
# rio-sketch and rio-gpio (the GPIO Manager's window) for the
# board, with the B1 musl toolchain at the board's options.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-$here/out}
gcc=$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-gcc
lua=$root/third_party/c/lua/src
mkdir -p "$out/lua"
for c in "$lua"/*.c; do
    o=$out/lua/$(basename "$c" .c).o
    [ "$o" -nt "$c" ] || "$gcc" -std=gnu99 -O2 -mcpu=sifive-u74 -DLUA_USE_POSIX -w -c "$c" -o "$o"
done
"$gcc" -static -std=gnu11 -O2 -mcpu=sifive-u74 -Wall -Wextra -Werror -I"$here/src" -I"$lua" \
    -I"$root/userland/gpio/src" -o "$out/rio-sketch" "$here/src/sketch.c" "$here/src/sketch_main.c" \
    "$root/userland/gpio/src/riogpio.c" "$out"/lua/*.o -lm
ui=$root/userland/ui
logo=$ui/apps/logo/src
"$gcc" -static -std=gnu11 -O3 -mcpu=sifive-u74 -Wall -Wextra -Werror -I"$here/src" -I"$logo" \
    -I"$ui/libui/src" -I"$ui/canvas/src" -I"$ui/protocol" -I"$root/third_party/c/stb" -o "$out/rio-gpio" \
    "$here/src/manager_main.c" "$logo/textarea.c" "$logo/keys.c" "$logo/logbook.c" \
    "$ui/libui/src/ui.c" "$ui/libui/src/ui_menu.c" "$ui"/canvas/src/*.c -lm
echo "$out/rio-sketch"
echo "$out/rio-gpio"
