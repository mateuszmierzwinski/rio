#!/bin/sh
# build_linux.sh — the Linux oracle's kernel for the VisionFive 2 (plan A1.2).
#
# Builds the pinned mainline kernel (docs/gpu/versions.md) for riscv64 with
# RIO's own cross toolchain (GCC 15.1 + GNU binutils 2.44, plan B1.1,
# tools/toolchain/build_musl_cross.sh), from the signed tarball,
# with patches/linux/<version>/*.patch applied in name order and the
# configuration fragment tools/linux/oracle.config merged over defconfig.
#
#   tools/linux/build_linux.sh            # Image, modules, dtbs
#
# Output (gitignored, per machine): .cache/linux-oracle/<version>/
#   Image, dtbs/starfive/*.dtb, modules/lib/modules/<release>/..., config,
#   BUILDINFO (version, tarball sha256, patch list, toolchain, timestamp).
#
# Reproducible: the source is verified against kernel.org's signed sha256 list,
# and the build's timestamp, user and host are fixed (KBUILD_BUILD_*), so the
# same inputs give the same Image. The work tree is in ~/.cache/rio-linux/.
#
# Why not the host's clang (LLVM=1): the kernel build also needs LLVM's binutils
# (llvm-nm, llvm-objcopy, ...), which Fedora's clang package does not ship and
# which cannot be installed without root; Fedora's GNU binutils are x86-only.
# The B1 toolchain carries GNU binutils built for riscv64, and GCC + GNU
# binutils is the kernel's most exercised configuration.
set -eu

VERSION=7.3.9
TARBALL=linux-$VERSION.tar.xz
TARBALL_SHA256=0b4e36affa68dcfe85fee4575e1760060fbf5d47b1794d63f9509c1a5dcc34ae
URL=https://cdn.kernel.org/pub/linux/kernel/v7.x/$TARBALL

root=$(cd "$(dirname "$0")/../.." && pwd)
work=${RIO_LINUX_WORK:-$HOME/.cache/rio-linux}
out="$root/.cache/linux-oracle/$VERSION"
fragment="$root/tools/linux/oracle.config"
patches="$root/patches/linux/$VERSION"
cross="$root/.cache/toolchains/riscv64-linux-musl/bin/riscv64-linux-musl-"
make_args="ARCH=riscv CROSS_COMPILE=$cross KBUILD_BUILD_TIMESTAMP=2026-12-14 KBUILD_BUILD_USER=rio KBUILD_BUILD_HOST=rio"

# require_toolchain stops early, with the remedy, when the B1 toolchain is absent.
require_toolchain() {
	[ -x "${cross}gcc" ] || { echo "build_linux: no ${cross}gcc: run tools/toolchain/build_musl_cross.sh first" >&2; exit 2; }
}

# fetch_source downloads the tarball once and checks its pinned sha256.
fetch_source() {
	mkdir -p "$work"
	[ -f "$work/$TARBALL" ] || curl -sSfL -o "$work/$TARBALL" "$URL"
	got=$(sha256sum "$work/$TARBALL" | cut -d' ' -f1)
	[ "$got" = "$TARBALL_SHA256" ] || { echo "build_linux: $TARBALL sha256 $got, expected $TARBALL_SHA256" >&2; exit 1; }
}

# patch_list prints the patches to apply, in order (none is a valid answer).
patch_list() {
	[ -d "$patches" ] || return 0
	find "$patches" -maxdepth 1 -name '*.patch' | sort
}

# prepare_tree extracts a fresh source tree and applies the patches, so a
# removed patch never lingers in the tree.
prepare_tree() {
	src="$work/src-$VERSION"
	rm -rf "$src"
	mkdir -p "$src"
	tar -xf "$work/$TARBALL" -C "$src" --strip-components=1
	for p in $(patch_list); do
		echo "build_linux: applying $(basename "$p")"
		patch -d "$src" -p1 --forward --quiet < "$p"
	done
}

# configure merges the fragment over defconfig and refuses a fragment line the
# final .config does not carry.
configure() {
	obj="$work/build-$VERSION"
	rm -rf "$obj"
	mkdir -p "$obj"
	# shellcheck disable=SC2086
	make -C "$src" O="$obj" $make_args defconfig > /dev/null
	"$src/scripts/kconfig/merge_config.sh" -m -O "$obj" "$obj/.config" "$fragment" > /dev/null
	# shellcheck disable=SC2086
	make -C "$src" O="$obj" $make_args olddefconfig > /dev/null
	check_config
}

# check_config compares every CONFIG_ line of the fragment with .config.
check_config() {
	missing=0
	grep -E '^CONFIG_[A-Z0-9_]+=' "$fragment" | while IFS= read -r want; do
		grep -qxF "$want" "$obj/.config" || { echo "build_linux: fragment line not in .config: $want" >&2; exit 1; }
	done || missing=1
	grep -E '^# CONFIG_[A-Z0-9_]+ is not set' "$fragment" | while IFS= read -r want; do
		name=$(echo "$want" | sed 's/^# \(CONFIG_[A-Z0-9_]*\) is not set$/\1/')
		! grep -q "^$name=" "$obj/.config" || { echo "build_linux: $name is set but the fragment unsets it" >&2; exit 1; }
	done || missing=1
	[ "$missing" -eq 0 ] || exit 1
}

# build makes the kernel image, the modules and the StarFive device trees.
build() {
	# shellcheck disable=SC2086
	make -C "$src" O="$obj" $make_args -j"$(nproc)" Image modules dtbs
}

# install_outputs copies what the board needs into $out and records BUILDINFO.
install_outputs() {
	rm -rf "$out"
	mkdir -p "$out/dtbs/starfive"
	cp "$obj/arch/riscv/boot/Image" "$out/Image"
	cp "$obj/arch/riscv/boot/dts/starfive/"*.dtb "$out/dtbs/starfive/"
	cp "$obj/.config" "$out/config"
	# shellcheck disable=SC2086
	make -C "$src" O="$obj" $make_args INSTALL_MOD_PATH="$out/modules" modules_install > /dev/null
	write_buildinfo
}

# write_buildinfo records what produced $out.
write_buildinfo() {
	{
		echo "version: $VERSION"
		echo "tarball_sha256: $TARBALL_SHA256"
		echo "release: $(cat "$obj/include/config/kernel.release")"
		echo "patches: $(patch_list | xargs -r -n1 basename | tr '\n' ' ')"
		echo "fragment_sha256: $(sha256sum "$fragment" | cut -d' ' -f1)"
		echo "compiler: $("${cross}gcc" --version | head -1)"
		echo "binutils: $("${cross}ld" --version | head -1)"
		echo "image_sha256: $(sha256sum "$out/Image" | cut -d' ' -f1)"
		echo "built: $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -n)"
	} > "$out/BUILDINFO"
}

require_toolchain
fetch_source
prepare_tree
configure
build
install_outputs
echo "build_linux: $out ready"
cat "$out/BUILDINFO"
