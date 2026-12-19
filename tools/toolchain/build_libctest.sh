#!/usr/bin/env bash
# build_libctest.sh — libc-test (plan B2.9), built for the board with the musl
# toolchain, as dynamic programs.
#
# MIT, fetched at a pinned commit and never committed. The programs and the
# two directories of libraries they open go to .cache/libc-test/out, one flat
# directory: tests/userland/runall runs all of it.
set -euo pipefail

COMMIT=63e36e934e8f2bedf645303a90b64098e2af6c8f
root="$(cd "$(dirname "$0")/../.." && pwd)"
tree="$root/.cache/libc-test/src-$COMMIT"
out="$root/.cache/libc-test/out"
cross="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-"

[ -x "${cross}gcc" ] || { echo "no musl toolchain: tools/toolchain/README.md" >&2; exit 1; }
if [ ! -d "$tree" ]; then
    mkdir -p "$root/.cache/libc-test"
    git clone -q https://repo.or.cz/libc-test.git "$tree.part"
    git -C "$tree.part" checkout -q --detach "$COMMIT"
    mv "$tree.part" "$tree"
fi
[ "$(git -C "$tree" rev-parse HEAD)" = "$COMMIT" ] || { echo "$tree is not at $COMMIT" >&2; exit 1; }

rm -rf "$out"
mkdir -p "$out"
common="$tree/src/common"
flags=(-std=c99 -D_POSIX_C_SOURCE=200809L -w -g -O1 -I"$common")
for f in mtest path print rand setrlim utf8 vmfill fdfill memfill; do
    "${cross}gcc" "${flags[@]}" -c "$common/$f.c" -o "$out/$f.o"
done
"${cross}ar" rc "$out/libtest.a" "$out"/*.o
for src in "$tree"/src/functional/*_dso.c "$tree"/src/regression/*_dso.c; do
    "${cross}gcc" "${flags[@]}" -fPIC -shared "$src" \
        -Wl,-soname,"$(basename "${src%.c}").so" -o "$out/$(basename "${src%.c}").so"
done
# two programs open theirs by this path, from the directory they run in
mkdir -p "$out/src/functional"
cp "$out"/tls_{align,init}_dso.so "$out/src/functional/"
for src in "$tree"/src/functional/*.c "$tree"/src/regression/*.c; do
    name="$(basename "${src%.c}")"
    case "$name" in *_dso) continue ;; esac
    needs=()
    # linked with their library, as the .mk files say; the *_dlopen ones open it
    case "$name" in tls_align | tls_init) needs=("$out/${name}_dso.so") ;; esac
    "${cross}gcc" "${flags[@]}" "$src" "${needs[@]}" "$out/libtest.a" -Wl,-rpath,'$ORIGIN' -rdynamic \
        -lpthread -lm -lrt -ldl -lcrypt -o "$out/$name" || echo "not built: $name" >&2
done
rm -f "$out"/*.o "$out/libtest.a"
echo "$(find "$out" -maxdepth 1 -type f ! -name '*.so' | wc -l) programs in $out"
