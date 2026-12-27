#!/bin/sh
# build_userland_musl.sh — minikern's userland libraries, cross-built against musl (plan B5).
#
#   tools/toolchain/build_userland_musl.sh            # every stage not yet built
#
# Cross-compiles with the B1 toolchain (.cache/toolchains/riscv64-linux-musl,
# tools/toolchain/build_musl_cross.sh) into a staging tree, laid out as the
# board's root will be (/usr/lib, /usr/include, pkg-config files): B5.7
# packages it into the image. Each stage is recorded in staging/.stages and
# skipped when its version is already there.
#
# B5.1: zlib, expat and zstd, static and shared. B5.2/B5.3/B5.5: libdrm,
# Vulkan-Headers + Vulkan-Loader and Vulkan-Tools' vulkaninfo, the same
# pinned sources as the Linux oracle (tools/linux/build_oracle_userland.sh),
# through a meson cross file and a CMake toolchain file generated here
# (.cache/b5/cross/) that search the staging tree only: nothing from the
# build host can reach a target binary. B5.4: Mesa, the Imagination Vulkan
# driver only, in two stages (build_mesahost says why). Sources are pinned by sha256
# and their release signatures were checked when the pins were taken:
#   zlib 1.4      — Mark Adler          5ED4 6A67 21D3 6558 7791 E2AA 783F CD8E 58BC AFBA
#   expat 2.11.0  — Sebastian Pipping   3176 EF7D B236 7F1F CA4F 306B 1F9B 0E90 9AF3 7285
#   zstd 1.6.0    — Zstandard release   4EF4 AC63 455F C9F4 545D 9B7D EF8F E995 28B5 2FFD
set -eu

me=build_userland_musl
# pins: one "file sha256 url" per line.
pins() {
	cat <<'PINS'
zlib-1.4.tar.xz 4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c https://zlib.net/zlib-1.4.tar.xz
expat-2.11.0.tar.xz 61e7614b602201c28a189dafee78f5bceaee192bbde46a930752ff09cf5542fa https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.xz
zstd-1.6.0.tar.gz 2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8 https://github.com/meta/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz
libdrm-2.4.134.tar.xz ac5e74d157830eb8bee44c6a6bf3ad49774ef0dd2a72bdad74a8f20308b52a95 https://dri.freedesktop.org/libdrm/libdrm-2.4.134.tar.xz
Vulkan-Headers-1.4.341.tar.gz 8876aad926b2e72bdefddc34885472d5332e2d20aa3ed57313466f0bc982cf3f https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.341.tar.gz
Vulkan-Loader-1.4.341.tar.gz 9a8c6f1aace4a03641429a09bc823073f2375abf2d62ac5a4d38c46e732b2d85 https://github.com/KhronosGroup/Vulkan-Loader/archive/refs/tags/v1.4.341.tar.gz
Vulkan-Tools-1.4.341.tar.gz a7d94a95e8c4b4331ab291638b16d1ce622cee9a1e65389790af3d3fbe2f98b7 https://github.com/KhronosGroup/Vulkan-Tools/archive/refs/tags/v1.4.341.tar.gz
mesa-26.3.2.tar.xz a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d https://archive.mesa3d.org/mesa-26.3.2.tar.xz
PINS
}

# shellcheck source=tools/toolchain/musl_cross_common.sh
. "$(dirname "$0")/musl_cross_common.sh"

build_zlib() {
	unpack zlib-1.4.tar.xz zlib
	CHOST=$host CC="$host-gcc" AR="$host-ar" RANLIB="$host-ranlib" CFLAGS="-O2 -fPIC" \
		./configure --prefix=/usr >/dev/null
	make -j "$jobs" >/dev/null
	make install DESTDIR="$staging" >/dev/null
}

build_expat() {
	unpack expat-2.11.0.tar.xz expat
	./configure --host=$host --prefix=/usr --enable-shared --enable-static \
		--without-docbook --without-examples --without-tests --without-xmlwf \
		CC="$host-gcc" CFLAGS="-O2" >/dev/null
	make -j "$jobs" >/dev/null
	make install DESTDIR="$staging" >/dev/null
}

build_zstd() {
	unpack zstd-1.6.0.tar.gz zstd
	make -C lib -j "$jobs" CC="$host-gcc" AR="$host-ar" PREFIX=/usr \
		libzstd.a libzstd libzstd.pc >/dev/null
	make -C lib install-static install-shared install-includes install-pc \
		PREFIX=/usr DESTDIR="$staging" >/dev/null
}

# write_cross_files writes the meson cross file and the CMake toolchain file
# for $host, both rooted in the staging tree.
write_cross_files() {
	mkdir -p "$base/cross"
	cat > "$base/cross/meson-riscv64-musl.ini" <<CROSS
[binaries]
c = '$tc/bin/$host-gcc'
cpp = '$tc/bin/$host-g++'
ar = '$tc/bin/$host-ar'
strip = '$tc/bin/$host-strip'
pkg-config = 'pkg-config'

[properties]
sys_root = '$staging'
pkg_config_libdir = '$staging/usr/lib/pkgconfig:$staging/usr/share/pkgconfig'

[host_machine]
system = 'linux'
cpu_family = 'riscv64'
cpu = 'riscv64'
endian = 'little'
CROSS
	cat > "$base/cross/riscv64-musl.cmake" <<CROSS
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR riscv64)
set(CMAKE_C_COMPILER $tc/bin/$host-gcc)
set(CMAKE_CXX_COMPILER $tc/bin/$host-g++)
set(CMAKE_FIND_ROOT_PATH $staging)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
CROSS
}

build_libdrm() {
	unpack libdrm-2.4.134.tar.xz libdrm
	meson_cross -Dintel=disabled -Dradeon=disabled -Damdgpu=disabled -Dnouveau=disabled \
		-Dvmwgfx=disabled -Domap=disabled -Dexynos=disabled -Dfreedreno=disabled \
		-Dtegra=disabled -Dvc4=disabled -Detnaviv=disabled \
		-Dcairo-tests=disabled -Dman-pages=disabled -Dvalgrind=disabled -Dtests=false
}

build_vulkan() {
	unpack Vulkan-Headers-1.4.341.tar.gz vk-headers
	cmake_cross
	unpack Vulkan-Loader-1.4.341.tar.gz vk-loader
	cmake_cross -DVULKAN_HEADERS_INSTALL_DIR="$staging/usr" -DBUILD_TESTS=OFF \
		-DBUILD_WSI_XCB_SUPPORT=OFF -DBUILD_WSI_XLIB_SUPPORT=OFF -DBUILD_WSI_WAYLAND_SUPPORT=OFF
}

build_vulkantools() {
	unpack Vulkan-Tools-1.4.341.tar.gz vk-tools
	cmake_cross -DVULKAN_HEADERS_INSTALL_DIR="$staging/usr" \
		-DBUILD_CUBE=OFF -DBUILD_ICD=OFF -DBUILD_VULKANINFO=ON \
		-DBUILD_WSI_XCB_SUPPORT=OFF -DBUILD_WSI_XLIB_SUPPORT=OFF \
		-DBUILD_WSI_WAYLAND_SUPPORT=OFF -DBUILD_WSI_DIRECTFB_SUPPORT=OFF
}

# Mesa's options for the Imagination Vulkan driver and nothing else, as on the
# Linux oracle (tools/linux/oracle-userland-board.sh).
mesa_options="-Dvulkan-drivers=imagination -Dgallium-drivers= -Dplatforms= -Dopengl=false -Dgles1=disabled
	-Dgles2=disabled -Degl=disabled -Dglx=disabled -Dgbm=disabled -Dvalgrind=disabled -Dlibunwind=disabled
	-Dvulkan-layers= -Dtools="

# RIO's patches to Mesa (patches/mesa/26.3.2, MIT as Mesa; docs/gpu/mesa-on-rio.md
# says what each is for and what to do when Mesa is updated). A changed patch is
# a new stage, so both Mesa builds are made again. The host's four programs
# (build_mesahost) are built unpatched: no patch touches what they compile.
mesa_patches_hash=$(cat "$root"/patches/mesa/26.3.2/*.patch | sha256sum | cut -c1-12)
apply_mesa_patches() {
	for p in "$root"/patches/mesa/26.3.2/*.patch; do
		patch -p1 --forward --quiet < "$p" || fail "mesa: $(basename "$p") did not apply"
	done
}

# build_mesahost builds the four programs of Mesa's own build that make its
# internal shaders: they run here, on the build host, and are no part of what
# the board gets. They need the host's LLVM, clang, libclc and SPIRV-Tools
# (Fedora: llvm-devel clang-devel libclc-devel libclc-spirv
# spirv-llvm-translator-devel spirv-tools spirv-tools-devel glslang).
build_mesahost() {
	unpack mesa-26.3.2.tar.xz mesa-host
	# shellcheck disable=SC2086  # the options are words
	PKG_CONFIG_PATH="$hosttools/lib/pkgconfig" CC=gcc CXX=g++ meson setup build --buildtype=release \
		$mesa_options -Dllvm=enabled -Dmesa-clc=enabled > setup.log 2>&1 || { tail -30 setup.log; fail "mesa-host setup"; }
	set -- $(ninja -C build -t targets all | sed -nE 's,^(src/([a-z0-9_]+/)*(mesa_clc|vtn_bindgen2|pdsc_precomp|pco_clc)): .*,\1,p')
	[ $# -eq 4 ] || fail "mesa-host: expected four programs, found: $*"
	ninja -C build -j "$jobs" "$@" > build.log 2>&1 || { tail -40 build.log; fail "mesa-host build"; }
	mkdir -p "$hosttools/bin"
	(cd build && cp "$@" "$hosttools/bin/")
}

# build_mesa cross-builds the driver, its shaders made by build_mesahost's
# programs. No LLVM on the board: this driver's own compiler does not use it.
build_mesa() {
	unpack mesa-26.3.2.tar.xz mesa
	apply_mesa_patches
	# shellcheck disable=SC2086
	PATH="$hosttools/bin:$PATH" PKG_CONFIG_SYSROOT_DIR="$staging" meson setup build \
		--cross-file "$base/cross/meson-riscv64-musl.ini" --prefix=/usr --libdir=lib --buildtype=release \
		$mesa_options -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
		> setup.log 2>&1 || { tail -30 setup.log; fail "mesa setup"; }
	ninja -C build -j "$jobs" > build.log 2>&1 || { grep -E 'error|undefined' build.log | head -20; tail -5 build.log; fail "mesa build"; }
	DESTDIR="$staging" ninja -C build install > /dev/null
}

# build_mesagl builds Mesa a second time for OpenGL ES through Zink (plan
# E2.4): libEGL, libGLESv2, libgbm and the Gallium library, no Vulkan driver
# (that is build_mesa's). It goes to a tree of its own, $base/mesa-gl-stage,
# and on the board to /opt/rio/gl/lib: put in /usr/lib, GTK would find an EGL
# and start drawing with it. A program that uses it is linked with
# -Wl,-z,stack-size=2097152: musl gives a thread 128 KiB, and Mesa's shader
# compiler runs off that (a store fault at the stack's guard page).
build_mesagl() {
	unpack mesa-26.3.2.tar.xz mesa-gl
	apply_mesa_patches
	PKG_CONFIG_SYSROOT_DIR="$staging" meson setup build \
		--cross-file "$base/cross/meson-riscv64-musl.ini" --prefix=/usr --libdir=lib --buildtype=release \
		-Dvulkan-drivers= -Dgallium-drivers=zink -Dplatforms= -Dopengl=true -Dgles1=disabled -Dgles2=enabled \
		-Degl=enabled -Dglx=disabled -Dgbm=enabled -Dllvm=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
		-Dvulkan-layers= -Dtools= > setup.log 2>&1 || { tail -30 setup.log; fail "mesa-gl setup"; }
	ninja -C build -j "$jobs" > build.log 2>&1 || { grep -E 'error|undefined' build.log | head -20; fail "mesa-gl build"; }
	rm -rf "$base/mesa-gl-stage"
	DESTDIR="$base/mesa-gl-stage" ninja -C build install > /dev/null
	"$host-gcc" -O2 -Wall -Wextra -Werror -o "$base/mesa-gl-stage/eglprobe" "$root/tests/gpu/gl/eglprobe.c" \
		-I"$base/mesa-gl-stage/usr/include" -L"$base/mesa-gl-stage/usr/lib" -lEGL -lGLESv2 \
		-Wl,-rpath-link,"$base/mesa-gl-stage/usr/lib" -Wl,-rpath-link,"$staging/usr/lib" -Wl,-z,stack-size=2097152
	"$host-gcc" -O2 -Wall -Wextra -Werror -o "$base/mesa-gl-stage/eglscanout" "$root/tests/gpu/gl/eglscanout.c" \
		-I"$base/mesa-gl-stage/usr/include" -L"$base/mesa-gl-stage/usr/lib" -lEGL -lGLESv2 \
		-Wl,-rpath-link,"$base/mesa-gl-stage/usr/lib" -Wl,-rpath-link,"$staging/usr/lib" -Wl,-z,stack-size=2097152
	for bench in glinfo gears teapot vpuframe; do # what glxinfo and glxgears are elsewhere (tests/gpu/gl/README.md)
		"$host-gcc" -O2 -Wall -Wextra -Werror -o "$base/mesa-gl-stage/$bench" "$root/tests/gpu/gl/$bench.c" \
			"$root/userland/ui/firefox/src/rio_window.c" -I"$root/userland/ui/firefox/src" -I"$root/userland/ui/protocol" \
			-I"$base/mesa-gl-stage/usr/include" -L"$base/mesa-gl-stage/usr/lib" -lEGL -lGLESv2 -lm \
			-Wl,-rpath,/opt/rio/gl/lib -Wl,-rpath-link,"$base/mesa-gl-stage/usr/lib" -Wl,-rpath-link,"$staging/usr/lib" \
			-Wl,-z,stack-size=2097152
	done
}

# check_libs verifies each library is there static and shared, for riscv64.
check_libs() {
	for lib in libz libexpat libzstd libdrm libvulkan; do
		case "$lib" in libz | libexpat | libzstd) [ -f "$staging/usr/lib/$lib.a" ] || fail "$lib.a missing" ;; esac
		so=$(readlink -f "$staging/usr/lib/$lib.so")
		kind=$(file -b "$so")
		case "$kind" in *"shared object"*"RISC-V"*) ;; *) fail "$lib.so is not a RISC-V shared object: $kind" ;; esac
		log "$lib: $(basename "$so")"
	done
	kind=$(file -b "$staging/usr/bin/vulkaninfo")
	case "$kind" in *"RISC-V"*"interpreter /lib/ld-musl-riscv64"*) ;; *) fail "vulkaninfo: $kind" ;; esac
	log "vulkaninfo: RISC-V, linked against musl's loader"
	driver="$staging/usr/lib/libvulkan_powervr_mesa.so"
	needs=$("$host-readelf" -d "$driver" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p' | sort | paste -sd' ')
	for need in $needs; do
		[ -e "$staging/usr/lib/$need" ] || [ -e "$tc/$host/lib/$need" ] || fail "the driver needs $need, which is nowhere"
	done
	log "libvulkan_powervr_mesa.so needs: $needs"
}

fetch_and_check
mkdir -p "$work" "$staging"
write_cross_files
run_stages zlib:1.4 expat:2.11.0 zstd:1.6.0 libdrm:2.4.134 vulkan:1.4.341 vulkantools:1.4.341 mesahost:26.3.2 "mesa:26.3.2-rio-$mesa_patches_hash" "mesagl:26.3.2-rio-$mesa_patches_hash"
check_libs
log "staging: $staging"
