#!/usr/bin/env bash
# package_userland.sh <output.tar>: the C, C++ and Vulkan stack as the board's
# root holds it (plan B5.7), an overlay to unpack at /.
#
#   /lib             musl: libc.so, and the loader's name for it
#   /usr/lib         libstdc++, libgcc_s, zlib, expat, zstd, libdrm, the Vulkan
#                    loader and Mesa's driver, each under the name programs ask
#                    for; stripped
#   /usr/share       where the loader finds the driver (icd.d), Mesa's drirc.d
#   /usr/bin         vulkaninfo
#   /usr/lib/rio     the tests: gpu/ (the ladder, show), cxx/
#
# From what build_musl_cross.sh, build_userland_musl.sh and Bazel have built;
# nothing is compiled here but the tests. /usr/share/rio-userland.txt lists every
# file with its sha256. Headers, static libraries and pkg-config files stay
# out: programs are not built on the board.
set -euo pipefail

out="$(realpath -m "$1")"
cd "$(dirname "$0")/../.."
tc="$PWD/.cache/toolchains/riscv64-linux-musl"
staging="$PWD/.cache/b5/staging"
strip="$tc/bin/riscv64-linux-musl-strip"
root="$(mktemp -d)"
trap 'rm -rf "$root"' EXIT

log() { echo "package_userland: $*"; }
[ -e "$staging/usr/lib/libvulkan_powervr_mesa.so" ] || { log "run tools/toolchain/build_userland_musl.sh first"; exit 1; }

# library <file>: into /usr/lib under its soname, stripped.
library() {
    local name
    name="$("$tc/bin/riscv64-linux-musl-readelf" -d "$1" | sed -n 's/.*SONAME.*\[\(.*\)\]/\1/p')"
    install -D -m 755 "$(readlink -f "$1")" "$root/usr/lib/${name:-$(basename "$1")}"
    "$strip" --strip-unneeded "$root/usr/lib/${name:-$(basename "$1")}"
}

install -D -m 755 "$tc/riscv64-linux-musl/lib/libc.so" "$root/lib/libc.so"
ln -s libc.so "$root/lib/ld-musl-riscv64.so.1"
for lib in "$tc"/riscv64-linux-musl/lib/{libstdc++.so.6,libgcc_s.so.1} \
    "$staging"/usr/lib/{libz,libexpat,libzstd,libdrm,libvulkan,libvulkan_powervr_mesa}.so; do
    library "$lib"
done
install -D -m 755 "$staging/usr/bin/vulkaninfo" "$root/usr/bin/vulkaninfo"
"$strip" "$root/usr/bin/vulkaninfo"
mkdir -p "$root/usr/share/vulkan"
cp -r "$staging/usr/share/vulkan/icd.d" "$root/usr/share/vulkan/"
cp -r "$staging/usr/share/drirc.d" "$root/usr/share/"

platform=(-c opt --platforms=//platforms:riscv64_linux_musl) # optimised, as the oracle's are: times are compared
ladder="t1_instance t2_buffer t3_transfer t4_compute t5_triangle t6_texture t7_blur"
targets=(//tests/cxx:cxx_test //tests/cxx:libplugin.so //tests/gpu/harness:vk_selftest //tests/gpu/show:show)
for t in $ladder; do targets+=("//tests/gpu/ladder:$t"); done
bazel build "${platform[@]}" "${targets[@]}" > /dev/null 2>&1 || { log "the tests do not build"; exit 1; }
for t in "${targets[@]}"; do
    case "$t" in //tests/cxx*) dir=cxx ;; *) dir=gpu ;; esac
    install -D -m 755 "$(bazel cquery "${platform[@]}" --output=files "$t" 2> /dev/null | head -1)" "$root/usr/lib/rio/$dir/${t##*:}"
done
install -m 755 tests/gpu/run_ladder.sh "$root/usr/lib/rio/gpu/"

(cd "$root" && find . -type f ! -name rio-userland.txt | sort | xargs sha256sum) > "$root.txt"
install -D -m 644 "$root.txt" "$root/usr/share/rio-userland.txt"
rm "$root.txt"
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 -C "$root" -cf "$out" lib usr
log "$out: $(tar -tf "$out" | grep -vc '/$') files, $(du -h "$out" | cut -f1)"
