#!/bin/sh
# build_musl_cross.sh — the pinned riscv64-linux-musl GCC toolchain (plan B1.1).
#
# C and C++ (libstdc++, libgcc, libgcc_s) for RIO's musl userland, from
# musl-cross-make at a pinned commit, with every source version pinned below
# and checked by musl-cross-make's own sha1 list. One C++ runtime for the whole
# userland: this toolchain's libstdc++ — never libc++ (GPU_BRINGUP_TASKS.md B1).
#
#   tools/toolchain/build_musl_cross.sh            # ~30-60 min on the laptop
#
# Output: .cache/toolchains/riscv64-linux-musl/ (gitignored, per machine), with
# BUILDINFO recording the pins. The sources and the build tree live in
# ~/.cache/rio-toolchain/ (outside the repository). Re-running with the same pins
# and an existing BUILDINFO that matches does nothing.
#
# Versions are recorded in docs/gpu/versions.md (Toolchain). Changing a pin
# here is a new line there.
set -eu

MCM_REPO=https://github.com/richfelker/musl-cross-make.git
MCM_COMMIT=33ed1915d66485ac9a5efd5995410bca6cd8ff26   # 2026-12-09, musl CVE-2026-40200/-6042/-107891 patches
TARGET=riscv64-linux-musl
GCC_VER=15.1.0
BINUTILS_VER=2.44
MUSL_VER=1.2.6
LINUX_VER=6.15.7
GMP_VER=6.3.0
MPC_VER=1.3.1
MPFR_VER=4.2.2

root=$(cd "$(dirname "$0")/../.." && pwd)
work=${RIO_TOOLCHAIN_WORK:-$HOME/.cache/rio-toolchain}
out="$root/.cache/toolchains/$TARGET"
pins="mcm=$MCM_COMMIT gcc=$GCC_VER binutils=$BINUTILS_VER musl=$MUSL_VER linux=$LINUX_VER gmp=$GMP_VER mpc=$MPC_VER mpfr=$MPFR_VER"

if [ -f "$out/BUILDINFO" ] && grep -qxF "pins: $pins" "$out/BUILDINFO"; then
	echo "build_musl_cross: $out already built with these pins"
	exit 0
fi

mkdir -p "$work"
if [ ! -d "$work/musl-cross-make/.git" ]; then
	git clone -q "$MCM_REPO" "$work/musl-cross-make"
fi
cd "$work/musl-cross-make"
git fetch -q origin
git -c advice.detachedHead=false checkout -q "$MCM_COMMIT"
[ "$(git rev-parse HEAD)" = "$MCM_COMMIT" ] || { echo "build_musl_cross: musl-cross-make is not at $MCM_COMMIT" >&2; exit 1; }

cat > config.mak <<CFG
TARGET = $TARGET
OUTPUT = $out
GCC_VER = $GCC_VER
BINUTILS_VER = $BINUTILS_VER
MUSL_VER = $MUSL_VER
LINUX_VER = $LINUX_VER
GMP_VER = $GMP_VER
MPC_VER = $MPC_VER
MPFR_VER = $MPFR_VER
# C and C++ only; shared libgcc_s and libstdc++ (B3a needs the .so files).
GCC_CONFIG += --enable-languages=c,c++
GCC_CONFIG += --disable-libsanitizer --disable-multilib
# The board is an RV64GC (U74): the lp64d ABI, rv64gc by default.
GCC_CONFIG += --with-arch=rv64gc --with-abi=lp64d
# Fedora has no makeinfo; the documentation is not needed.
COMMON_CONFIG += MAKEINFO=true
# GCC 15.1 predates C++20 char8_t: the host GCC 16 defaults to C++20, where u8"" is
# char8_t, and libcody stops compiling. -fno-char8_t restores the old literals without
# changing any standard (libcody insists on exactly C++11; forcing -std= broke that).
COMMON_CONFIG += CFLAGS="-O2" CXXFLAGS="-O2 -fno-char8_t"
# Reproducible enough: no build path in the debug info of the runtime libraries.
COMMON_CONFIG += --with-debug-prefix-map=$work=/src
CFG

# The host compiler without ccache: a toolchain build is a one-off.
export CC=/usr/bin/gcc CXX=/usr/bin/g++
make -j"$(nproc)" MAKEINFO=true
rm -rf "$out"
make install MAKEINFO=true

{
	echo "target: $TARGET"
	echo "pins: $pins"
	echo "built: $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -n) with $(/usr/bin/gcc --version | head -1)"
	echo "gcc: $("$out/bin/$TARGET-gcc" --version | head -1)"
} > "$out/BUILDINFO"
echo "build_musl_cross: $out ready"
