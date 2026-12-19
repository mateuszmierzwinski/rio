#!/usr/bin/env bash
# build_cts.sh <work directory> <riscv64 GNU ld> [<musl toolchain>]: deqp-vk,
# the Vulkan conformance tests, for the Linux oracle's Debian (plan A9.1), or,
# given RIO's toolchain (.cache/toolchains/riscv64-linux-musl, or a copy with
# its riscv64-linux-musl/ and lib/gcc/), for minikern (plan D5.1).
#
# Runs on any x86-64 host with clang, cmake, ninja, python3 and dpkg-deb; no
# root. The linker is RIO's own (.cache/toolchains/riscv64-linux-musl/bin/
# riscv64-linux-musl-ld): a linker does not care which C library it links.
#
#   1. the sysroot: glibc and libstdc++ of Debian trixie riscv64, the oracle's
#      own release, each package checked against the archive's index (its
#      SHA-256, the index over TLS); or the toolchain's musl and libstdc++;
#   2. VK-GL-CTS at the pinned commit, its own dependencies as its
#      fetch_sources.py pins them;
#   3. deqp-vk for the target without a window system: the tests of A9.2 draw to
#      memory. (The target called "null" tests a stand-in, not the driver.)
#
# The result is <work directory>/out: deqp-vk, the data it reads, BUILDINFO.
set -euo pipefail

work="$1" ld="$(readlink -f "$2")" musl="${3:+$(readlink -f "$3")}"
if [ -n "$musl" ]; then
    triple=riscv64-linux-musl sysroot="$musl/riscv64-linux-musl" gcc="$musl"
else
    triple=riscv64-linux-gnu sysroot="$work/sysroot" gcc="$work/sysroot/usr"
fi
tag=vulkan-cts-1.4.7.2
commit=bd3cef040530c66b56a7ad0dbb4d853e44588d5b
mirror=https://deb.debian.org/debian
packages="libc6 libc6-dev linux-libc-dev libgcc-s1 libgcc-14-dev libstdc++6 libstdc++-14-dev libcrypt-dev libcrypt1"

log() { echo "build_cts: $*"; }
mkdir -p "$work/debs" "$work/sysroot"
cd "$work"

fetch_sysroot() {
    curl -fsS "$mirror/dists/trixie/main/binary-riscv64/Packages.xz" | xz -d > Packages
    local name file sum
    for name in $packages; do
        read -r file sum < <(awk -v want="$name" '
            /^Package: /{p=$2} /^Filename: /{f=$2} /^SHA256: /{if (p == want) {print f, $2; exit}}' Packages)
        [ -n "$file" ] || { log "no package $name"; exit 1; }
        curl -fsS -o "debs/$name.deb" "$mirror/$file"
        echo "$sum  debs/$name.deb" | sha256sum -c --quiet -
        dpkg-deb -x "debs/$name.deb" sysroot
    done
    [ -e sysroot/lib ] || ln -s usr/lib sysroot/lib # Debian's merged /usr
}

fetch_cts() {
    [ -d cts ] || git -c advice.detachedHead=false clone -q --depth 1 --branch "$tag" https://github.com/KhronosGroup/VK-GL-CTS cts
    [ "$(git -C cts rev-parse HEAD)" = "$commit" ] || { log "$tag is not $commit"; exit 1; }
    (cd cts && python3 external/fetch_sources.py > ../fetch.log 2>&1) || { tail -20 fetch.log; exit 1; }
}

configure() {
    cat > riscv64.cmake <<CMAKE
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR riscv64)
set(CMAKE_SYSROOT $sysroot)
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET $triple)
set(CMAKE_CXX_COMPILER_TARGET $triple)
set(flags "-march=rv64gc -mabi=lp64d --gcc-toolchain=$gcc")
set(CMAKE_C_FLAGS_INIT "\${flags}")
set(CMAKE_CXX_FLAGS_INIT "\${flags}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "--ld-path=$ld")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "--ld-path=$ld")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
CMAKE
    rm -rf build
    cmake -S cts -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$work/riscv64.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DDEQP_TARGET=vulkan_headless -DSELECTED_BUILD_TARGETS="deqp-vk" -DDE_CPU=DE_CPU_RISCV_64 -DDE_PTR_SIZE=8 \
        > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
}

[ -n "$musl" ] || { log "sysroot"; fetch_sysroot; }
log "sources"; fetch_cts
log "configure"; configure
log "build"; nice ninja -C build deqp-vk > build.log 2>&1 || { grep -E 'error|undefined' build.log | head -20; tail -5 build.log; exit 1; }
rm -rf out; mkdir out
cp build/external/vulkancts/modules/vulkan/deqp-vk out/
cp -r build/external/vulkancts/modules/vulkan/vulkan out/ 2> /dev/null || true
target() {
    if [ -n "$musl" ]; then
        cat "$musl/BUILDINFO"
    else
        for p in $packages; do dpkg-deb -f "debs/$p.deb" Package Version | paste -sd' '; done
    fi
}
{ echo "deqp-vk $tag $commit for $triple"; clang --version | head -1; "$ld" --version | head -1; target; } > out/BUILDINFO
log "done: $(du -sh out | cut -f1)"
