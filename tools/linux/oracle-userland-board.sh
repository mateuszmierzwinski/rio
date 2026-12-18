#!/bin/sh
# oracle-userland-board.sh — builds the oracle's GPU userland ON the board (plan A6.2).
#
# Run by tools/linux/build_oracle_userland.sh in the Debian root (the disk
# oracle), with the source tarballs already in $SRC and checked there. Builds
# natively (riscv64, glibc) and installs to /usr/local:
#   libdrm (core only: Mesa's pvr winsys needs no vendor library),
#   Vulkan-Headers, Vulkan-Loader and Vulkan-Tools' vulkaninfo,
#   Mesa with only the Imagination Vulkan driver (A6.3: no GL, no gallium).
#   The pvr shader compiler is NIR-based, but Mesa 26.3 builds the driver's
#   internal OpenCL C kernels with mesa_clc, which needs LLVM 19, Clang,
#   libclc and the SPIR-V translator at build time (Debian's),
# with every window-system option off: the test ladder is headless (A7).
# A stage whose version is already installed is skipped.
# Writes what it built to /usr/local/share/rio-oracle-userland.txt.
set -eu

SRC=${SRC:-/root/rio-src}
BUILD=${BUILD:-/root/rio-build}
PREFIX=/usr/local
JOBS=$(nproc)
VK=1.4.341
DRM=2.4.134
MESA=26.3.2

log() { echo "oracle-userland: $*"; }

# build_tools installs what the four builds need, from Debian.
build_tools() {
	DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends \
		meson ninja-build cmake pkg-config python3 xz-utils \
		python3-mako python3-yaml python3-packaging bison flex glslang-tools \
		libexpat1-dev zlib1g-dev libzstd-dev \
		llvm-dev libclang-dev libclang-cpp19-dev libclc-19-dev libllvmspirvlib-19-dev \
		spirv-tools >/dev/null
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

# build_mesa builds Mesa's Imagination Vulkan driver and nothing else.
build_mesa() {
	unpack "mesa-$MESA.tar.xz" mesa
	cd "$BUILD/mesa"
	PKG_CONFIG_PATH="$PREFIX/lib/$(gcc -print-multiarch)/pkgconfig:$PREFIX/share/pkgconfig" \
		meson setup build --prefix="$PREFIX" --buildtype=release \
		-Dvulkan-drivers=imagination -Dgallium-drivers= -Dplatforms= \
		-Dopengl=false -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled \
		-Dgbm=disabled -Dllvm=enabled -Dvalgrind=disabled -Dlibunwind=disabled \
		-Dvulkan-layers= -Dtools= > "$BUILD/mesa-setup.log" 2>&1 ||
		{ tail -40 "$BUILD/mesa-setup.log"; return 1; }
	ninja -C build -j "$JOBS" > "$BUILD/mesa-build.log" 2>&1 ||
		{ tail -40 "$BUILD/mesa-build.log"; return 1; }
	ninja -C build install >/dev/null
}

# have reports whether stage $1 is installed at version $2.
have() {
	grep -qx "stage $1 $2" "$PREFIX/share/rio-oracle-userland.stages" 2>/dev/null
}

# done_stage records that stage $1 is installed at version $2.
done_stage() {
	echo "stage $1 $2" >> "$PREFIX/share/rio-oracle-userland.stages"
}

# manifest records what is installed, read back from the installed files.
manifest() {
	{
		echo "built $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -srm)"
		echo "libdrm $(pkg-config --modversion libdrm)"
		echo "vulkan-headers $(pkg-config --modversion vulkan 2>/dev/null || echo "$VK")"
		echo "vulkan-loader $(readlink -f $PREFIX/lib/*/libvulkan.so.1 $PREFIX/lib/libvulkan.so.1 2>/dev/null | head -1)"
		echo "vulkaninfo $(command -v vulkaninfo)"
		echo "mesa $(ls $PREFIX/lib/*/libvulkan_powervr_mesa.so $PREFIX/lib/libvulkan_powervr_mesa.so 2>/dev/null | head -1) $MESA"
		echo "icd $(ls $PREFIX/share/vulkan/icd.d/ 2>/dev/null | tr '\n' ' ')"
		echo "sources:"
		cd "$SRC" && sha256sum ./*.tar.*
	} > "$PREFIX/share/rio-oracle-userland.txt"
}

mkdir -p "$BUILD" "$PREFIX/share"
log "build tools"
build_tools
if have base "$DRM-$VK"; then
	log "libdrm $DRM and Vulkan $VK already installed"
else
	log "libdrm $DRM"
	build_libdrm
	log "Vulkan-Headers, Vulkan-Loader, Vulkan-Tools $VK"
	build_vulkan
	done_stage base "$DRM-$VK"
fi
ldconfig
if have mesa "$MESA"; then
	log "Mesa $MESA already installed"
else
	log "Mesa $MESA (imagination)"
	build_mesa
	done_stage mesa "$MESA"
fi
ldconfig
manifest
log "done"
cat "$PREFIX/share/rio-oracle-userland.txt"
