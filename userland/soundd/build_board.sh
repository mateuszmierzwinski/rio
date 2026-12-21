#!/bin/sh
# Builds soundd's programs for the board with the B1 musl toolchain (Bazel's
# riscv64 userland integration is plan B1.2). Out: $1 (default ./out).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=${1:-$here/out}
tc=$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl
mkdir -p "$out/obj"
cflags="-O3 -mcpu=sifive-u74 -fno-math-errno -ftree-vectorize -I$here/src -I$root"
for f in "$here"/src/*.c; do
    "$tc-gcc" -std=gnu11 -Wall -Wextra -Werror $cflags -c "$f" -o "$out/obj/$(basename "$f" .c).o"
done
for f in "$root"/third_party/c/audiologic/core/dsp/*.cc; do
    case $(basename "$f") in
    biquad.cc | portable_math.cc | matrix_decode.cc | matrix_render.cc | steering.cc | wola.cc | stft_stager.cc | \
        ambient_split.cc | rt_guard.cc | band_split.cc | field_synth.cc | coherence_gate.cc | distance_stage.cc)
        fast="" ;;      # feedback: no -ffast-math (third_party/c/audiologic/BUILD)
    *) fast="-ffast-math" ;;
    esac
    "$tc-g++" -std=c++20 -Wno-unused-parameter $cflags $fast -c "$f" -o "$out/obj/al_$(basename "$f" .cc).o"
done
"$tc-g++" -std=c++20 -Wall -Wextra $cflags -c "$here/src/stage_audiologic.cc" -o "$out/obj/stage_audiologic.o"
"$tc-gcc" -std=gnu11 -Wall -Wextra -Werror $cflags -c "$here/test/soundd_bench.c" -o "$out/obj/soundd_bench.o"
"$tc-g++" -static -o "$out/soundd_bench" "$out"/obj/*.o -lm
echo "$out/soundd_bench"
