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
    case $(basename "$f") in soundd_main.c | streamplay_main.c) continue ;; esac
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
# Every source but the two programs' mains is shared; each program links its own.
for prog in soundd_main:src streamplay_main:src soundd_bench:test; do
    name=${prog%%:*}
    "$tc-gcc" -std=gnu11 -Wall -Wextra -Werror $cflags -c "$here/${prog##*:}/$name.c" -o "$out/$name.o"
done
"$tc-g++" -static -o "$out/soundd" "$out/soundd_main.o" "$out"/obj/*.o -lm
"$tc-g++" -static -o "$out/soundd_bench" "$out/soundd_bench.o" "$out"/obj/*.o -lm
"$tc-gcc" -static -o "$out/streamplay" "$out/streamplay_main.o" "$out/obj/stream_client.o" -lm
echo "$out/soundd $out/streamplay $out/soundd_bench"
