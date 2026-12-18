#!/bin/sh
# oracle-userland-board.sh — builds the oracle's GPU userland ON the board (plan A6.2).
#
# Run by tools/linux/build_oracle_userland.sh in the Debian root (the disk
# oracle), with the source tarballs already in $SRC and checked there. Builds
# natively (riscv64, glibc) and installs to /usr/local:
#   libdrm (core only: Mesa's pvr winsys needs no vendor library),
#   Vulkan-Headers, Vulkan-Loader and Vulkan-Tools' vulkaninfo,
# with every window-system option off: the test ladder is headless (A7).
# Writes what it built to /usr/local/share/rio-oracle-userland.txt.
set -eu

SRC=${SRC:-/root/rio-src}
BUILD=${BUILD:-/root/rio-build}
PREFIX=/usr/local
JOBS=$(nproc)
VK=1.4.341
DRM=2.4.134

log() { echo "oracle-userland: $*"; }

# build_tools installs what the four builds need, from Debian.
build_tools() {
	DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends \
		meson ninja-build cmake pkg-config python3 xz-utils >/dev/null
}

# unpack extracts one tarball into a fresh directory under $BUILD.
unpack() {
	rm -rf "${BUILD:?}/$2"
	mkdir -p "$BUILD/$2"
	tar -C "$BUILD/$2" --strip-components=1 -xf "$SRC/$1"
}

build_libdrm() {
	unpack "libdrm-$DRM.tar.xz" libdrm
	cd "$BUILD/libdrm"
	meson setup build --prefix="$PREFIX" --buildtype=release \
		-Dintel=disabled -Dradeon=disabled -Damdgpu=disabled -Dnouveau=disabled \
		-Dvmwgfx=disabled -Domap=disabled -Dexynos=disabled -Dfreedreno=disabled \
		-Dtegra=disabled -Dvc4=disabled -Detnaviv=disabled \
		-Dcairo-tests=disabled -Dman-pages=disabled -Dvalgrind=disabled -Dtests=false >/dev/null
	ninja -C build -j "$JOBS" >/dev/null
	ninja -C build install >/dev/null
}

# cmake_build configures, builds and installs one Khronos project.
cmake_build() {
	dir=$1
	shift
	cmake -S "$BUILD/$dir" -B "$BUILD/$dir/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX="$PREFIX" "$@" >/dev/null
	ninja -C "$BUILD/$dir/build" -j "$JOBS" >/dev/null
	ninja -C "$BUILD/$dir/build" install >/dev/null
}

build_vulkan() {
	unpack "Vulkan-Headers-$VK.tar.gz" headers
	cmake_build headers
	unpack "Vulkan-Loader-$VK.tar.gz" loader
	cmake_build loader -DVULKAN_HEADERS_INSTALL_DIR="$PREFIX" \
		-DBUILD_WSI_XCB_SUPPORT=OFF -DBUILD_WSI_XLIB_SUPPORT=OFF \
		-DBUILD_WSI_WAYLAND_SUPPORT=OFF -DBUILD_TESTS=OFF
	unpack "Vulkan-Tools-$VK.tar.gz" tools
	cmake_build tools -DVULKAN_HEADERS_INSTALL_DIR="$PREFIX" \
		-DBUILD_CUBE=OFF -DBUILD_ICD=OFF -DBUILD_VULKANINFO=ON \
		-DBUILD_WSI_XCB_SUPPORT=OFF -DBUILD_WSI_XLIB_SUPPORT=OFF \
		-DBUILD_WSI_WAYLAND_SUPPORT=OFF -DBUILD_WSI_DIRECTFB_SUPPORT=OFF
}

# manifest records what is installed, read back from the installed files.
manifest() {
	{
		echo "built $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -srm)"
		echo "libdrm $(pkg-config --modversion libdrm)"
		echo "vulkan-headers $(pkg-config --modversion vulkan 2>/dev/null || echo "$VK")"
		echo "vulkan-loader $(readlink -f $PREFIX/lib/*/libvulkan.so.1 $PREFIX/lib/libvulkan.so.1 2>/dev/null | head -1)"
		echo "vulkaninfo $(command -v vulkaninfo)"
		echo "sources:"
		cd "$SRC" && sha256sum ./*.tar.*
	} > "$PREFIX/share/rio-oracle-userland.txt"
}

mkdir -p "$BUILD" "$PREFIX/share"
log "build tools"
build_tools
log "libdrm $DRM"
build_libdrm
log "Vulkan-Headers, Vulkan-Loader, Vulkan-Tools $VK"
build_vulkan
ldconfig
manifest
log "done"
cat "$PREFIX/share/rio-oracle-userland.txt"
