#!/bin/sh
# build_gtk_musl.sh — GTK3's stack, cross-built against musl (plan E4.9).
#
#   tools/toolchain/build_gtk_musl.sh            # every stage not yet built
#
# Into the B5 staging tree, after build_userland_musl.sh (zlib, expat) and
# build_media_musl.sh (freetype, fribidi, harfbuzz, libffi): pcre2, glib,
# pixman, libpng, fontconfig, cairo, pango, gdk-pixbuf, atk, libepoxy and
# libxkbcommon; then RIO's libwayland (upstream 1.26.0 with RIO's transport on
# ports overlaid from third_party/c/wayland, E4.8: the client library, cursor,
# egl, and a host wayland-scanner), wayland-protocols, and GTK 3 itself with
# only its Wayland backend (E4.9). Third-party libraries built from fetched
# sources; none of their code enters the repository (GTK is LGPL-2.1+, linked
# as a shared library, as ffmpeg is). glib's code generators run on the host (the host's
# own glib tools, named in a cross file of this script's).
#
# Sources are pinned by sha256. Checked when the pins were taken (2026-12-22):
# glib, pango, gdk-pixbuf, atk (GNOME's published sha256sums), cairo
# and fontconfig (their sha256sums), pixman (its sha512); pcre2's signature,
# Nicholas Wilson BACF 71F1 0404 D576 1C09 D392 021D E40B FB63 B406. libpng,
# libepoxy and libxkbcommon: their release archives over HTTPS, pinned.
# wayland and wayland-protocols: the archives vendored libwayland was checked
# from (third_party/c/wayland/PROVENANCE.md, signatures good). gtk 3.24.52:
# GNOME's published sha256sum. xkeyboard-config 2.47: its signature good,
# Sergey Udaltsov FFB4 CCD2 75AA A422 F5F9 808E 0661 D98F C933 A145.
set -eu

me=build_gtk_musl

pins() {
	cat <<'PINS'
pcre2-10.50.tar.bz2 7fab184d17d8f24f52deb4eb3782af7484541913cbc75295c5d292b1cf9e1a1d https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.50/pcre2-10.50.tar.bz2
glib-2.90.3.tar.xz 03210c169b2e5f122fd7e12070c7423f4fbf9139cecdeb9c6a11ef4d46773574 https://download.gnome.org/sources/glib/2.90/glib-2.90.3.tar.xz
pixman-0.46.4.tar.xz a098c33924754ad43f981b740f6d576c70f9ed1006e12221b1845431ebce1239 https://cairographics.org/releases/pixman-0.46.4.tar.xz
libpng-1.6.59.tar.xz d80dd2a38a37f803cb9b6ac7b14bd6e74ddc3b654780a8380bdf93523fdb4389 https://download.sourceforge.net/libpng/libpng-1.6.59.tar.xz
fontconfig-2.18.4.tar.xz 95013637eff5f81d4871dd16cd098c273264c16d0f9f0b27cc43b81b2794bee3 https://gitlab.freedesktop.org/api/v4/projects/890/packages/generic/fontconfig/2.18.4/fontconfig-2.18.4.tar.xz
cairo-1.18.6.tar.xz 1c767308174337a74694da0f3ec069c271452163a1ef4540964c50c301f157d4 https://cairographics.org/releases/cairo-1.18.6.tar.xz
pango-1.58.3.tar.xz bab2411e28bfa926997be9846761ca67f6eb333f57d3bd6ef27fc576f9a38aac https://download.gnome.org/sources/pango/1.58/pango-1.58.3.tar.xz
gdk-pixbuf-2.44.8.tar.xz 919f529512961a12e81cd4b4b466a48c3933469e7f9a310c6513cd4fb252ba3c https://download.gnome.org/sources/gdk-pixbuf/2.44/gdk-pixbuf-2.44.8.tar.xz
atk-2.38.0.tar.xz ac4de2a4ef4bd5665052952fe169657e65e895c5057dffb3c2a810f6191a0c36 https://download.gnome.org/sources/atk/2.38/atk-2.38.0.tar.xz
libepoxy-1.5.10.tar.gz a7ced37f4102b745ac86d6a70a9da399cc139ff168ba6b8002b4d8d43c900c15 https://github.com/anholt/libepoxy/archive/refs/tags/1.5.10.tar.gz
libxkbcommon-1.13.3.tar.gz b50339154ec5351fe985cfa874cd3367e1e656b2688a1f23f3ed856fbb94d6f2 https://github.com/xkbcommon/libxkbcommon/archive/refs/tags/xkbcommon-1.13.3.tar.gz
wayland-1.26.0.tar.xz 64176eaa46e4969903e286f8e5ef8331affc17fdf03ac9b58381d2b23162b7a3 https://gitlab.freedesktop.org/wayland/wayland/-/releases/1.26.0/downloads/wayland-1.26.0.tar.xz
wayland-protocols-1.50.tar.xz 4460c20cfcf68b994a5ee206ed15fc19ad312f16c96075186e83b0e3f4aa48a5 https://gitlab.freedesktop.org/wayland/wayland-protocols/-/releases/1.50/downloads/wayland-protocols-1.50.tar.xz
mesa-26.3.2.tar.xz a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d https://archive.mesa3d.org/mesa-26.3.2.tar.xz
xkeyboard-config-2.47.tar.xz e59984416a72d58b46a52bfec1b1361aa7d84354628227ee2783626c7a6db6b6 https://www.x.org/releases/individual/data/xkeyboard-config/xkeyboard-config-2.47.tar.xz
gtk-3.24.52.tar.xz 80931fa472a77b9a164f6740e3c0b444fac6770054632d35a7ff9d679e5e7b9f https://download.gnome.org/sources/gtk/3.24/gtk-3.24.52.tar.xz
PINS
}

# shellcheck source=tools/toolchain/musl_cross_common.sh
. "$(dirname "$0")/musl_cross_common.sh"

# The cross file with glib's code generators named (the host's, which run
# here), and the staging tree on the linker's search for libraries' libraries.
gtk_cross="$base/cross/meson-riscv64-musl-gtk.ini"
write_gtk_cross() {
	sed 's/^\[binaries\]$/[binaries]\nglib-compile-resources = '"'"'\/usr\/bin\/glib-compile-resources'"'"'\nglib-compile-schemas = '"'"'\/usr\/bin\/glib-compile-schemas'"'"'\nglib-mkenums = '"'"'\/usr\/bin\/glib-mkenums'"'"'\nglib-genmarshal = '"'"'\/usr\/bin\/glib-genmarshal'"'"'\ngdbus-codegen = '"'"'\/usr\/bin\/gdbus-codegen'"'"'/' \
		"$base/cross/meson-riscv64-musl.ini" > "$gtk_cross"
	# A library's own NEEDED libraries are found in the staging tree when a
	# program is linked against it.
	printf "\n[built-in options]\nc_link_args = ['-Wl,-rpath-link=%s/usr/lib']\ncpp_link_args = ['-Wl,-rpath-link=%s/usr/lib']\n" \
		"$staging" "$staging" >> "$gtk_cross"
}

# The build machine's pkg-config: the host tools' .pc files (the host
# wayland-scanner), without the staging tree's sysroot, which meson would
# otherwise lay over a host program's path too.
host_pc="$base/cross/host-pkg-config"
native_file="$base/cross/meson-native.ini"
write_native_file() {
	printf '#!/bin/sh\nunset PKG_CONFIG_SYSROOT_DIR\nPKG_CONFIG_LIBDIR=%s/lib/pkgconfig exec pkg-config "$@"\n' \
		"$hosttools" > "$host_pc"
	chmod +x "$host_pc"
	printf "[binaries]\npkg-config = '%s'\n" "$host_pc" > "$native_file"
}

# meson_gtk: meson_cross, through the cross file above.
meson_gtk() {
	PKG_CONFIG_SYSROOT_DIR="$staging" meson setup build --cross-file "$gtk_cross" --native-file "$native_file" \
		--prefix=/usr --libdir=lib --buildtype=release "$@" > setup.log 2>&1 || { tail -30 setup.log; fail "$(basename "$PWD") setup"; }
	ninja -C build -j "$jobs" > build.log 2>&1 || { grep -E 'error' build.log | head -20; tail -5 build.log; fail "$(basename "$PWD") build"; }
	DESTDIR="$staging" ninja -C build install >/dev/null
}

# Its own configure, not CMake: only that build versions the symbols glib's
# headers name (pcre2_..._8@PCRE2_10.47).
build_pcre2() {
	unpack pcre2-10.50.tar.bz2 pcre2
	./configure --host=$host --prefix=/usr --enable-shared --disable-static --disable-pcre2grep-libz \
		--disable-pcre2grep-libbz2 --disable-pcre2test-libedit CC="$host-gcc" CFLAGS="-O2" > configure.log 2>&1 ||
		{ tail -20 configure.log; fail "pcre2 configure"; }
	make -j "$jobs" > build.log 2>&1 || { tail -20 build.log; fail "pcre2 build"; }
	make install DESTDIR="$staging" >/dev/null
}

build_glib() {
	unpack glib-2.90.3.tar.xz glib
	meson_gtk -Dtests=false -Dintrospection=disabled -Dselinux=disabled -Dlibmount=disabled -Dnls=disabled \
		-Dman-pages=disabled -Ddocumentation=false -Dsysprof=disabled -Dglib_debug=disabled
}

build_pixman() {
	unpack pixman-0.46.4.tar.xz pixman
	meson_gtk -Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled
}

build_libpng() {
	unpack libpng-1.6.59.tar.xz libpng
	cmake_cross -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DPNG_STATIC=OFF
}

build_fontconfig() {
	unpack fontconfig-2.18.4.tar.xz fontconfig
	meson_gtk -Dtests=disabled -Ddoc=disabled -Dtools=disabled -Dnls=disabled -Dcache-build=disabled \
		-Dxml-backend=expat
}

build_cairo() {
	unpack cairo-1.18.6.tar.xz cairo
	meson_gtk -Dtests=disabled -Dxlib=disabled -Dxcb=disabled -Dquartz=disabled -Dglib=enabled \
		-Dfreetype=enabled -Dfontconfig=enabled -Dpng=enabled -Dspectre=disabled -Dsymbol-lookup=disabled
}

build_pango() {
	unpack pango-1.58.3.tar.xz pango
	meson_gtk -Dintrospection=disabled -Dbuild-testsuite=false -Dbuild-examples=false -Ddocumentation=false \
		-Dman-pages=false -Dsysprof=disabled -Dlibthai=disabled -Dxft=disabled -Dcairo=enabled -Dfontconfig=enabled \
		-Dfreetype=enabled
}

build_gdkpixbuf() {
	unpack gdk-pixbuf-2.44.8.tar.xz gdk-pixbuf
	meson_gtk -Dintrospection=disabled -Ddocumentation=false -Dman=false -Dtests=false -Dinstalled_tests=false \
		-Dpng=enabled -Djpeg=disabled -Dtiff=disabled -Dgif=disabled -Dothers=disabled -Dglycin=disabled \
		-Dgio_sniffing=false -Dthumbnailer=disabled -Dbuiltin_loaders=png
}

# atk's last standalone release: GTK3 needs the library, glib only; the
# accessibility bus (at-spi2-core, D-Bus, libxml2) is not on the board.
build_atk() {
	unpack atk-2.38.0.tar.xz atk
	meson_gtk -Dintrospection=false -Ddocs=false
}

# Khronos's EGL headers (Apache-2.0, khrplatform.h MIT), from the Mesa archive
# build_userland_musl.sh pins: libepoxy's EGL face includes them, and GTK's
# Wayland backend includes that. No EGL library comes with them: libepoxy
# looks for one when a program asks for GL, and GTK carries on without.
build_eglheaders() {
	unpack mesa-26.3.2.tar.xz mesa-headers
	mkdir -p "$staging/usr/include/EGL" "$staging/usr/include/KHR"
	cp include/EGL/egl.h include/EGL/eglext.h include/EGL/eglplatform.h "$staging/usr/include/EGL/"
	cp include/KHR/khrplatform.h "$staging/usr/include/KHR/"
}

build_epoxy() {
	unpack libepoxy-1.5.10.tar.gz libepoxy
	meson_gtk -Dglx=no -Degl=yes -Dx11=false -Dtests=false -Ddocs=false -Dc_args="-I$staging/usr/include" # no egl.pc: the headers by path
}

build_xkbcommon() {
	unpack libxkbcommon-1.13.3.tar.gz libxkbcommon
	meson_gtk -Denable-x11=false -Denable-wayland=false -Denable-docs=false -Denable-tools=false \
		-Denable-xkbregistry=false -Dxkb-config-root=/usr/share/X11/xkb
}

# The files RIO changed or added in libwayland (third_party/c/wayland/src):
# laid over upstream's, so upstream's meson builds the libraries with RIO's
# transport inside. Their hash names the stage: a change to them rebuilds it.
wayland_rio="connection.c wayland-client.c wayland-private.h wayland-server.c rio-port.c rio-port.h rio-transport.c rio-transport.h"
wayland_rio_hash=$(cd "$root/third_party/c/wayland/src" && cat $wayland_rio | sha256sum | cut -c1-12)
# GTK 3 with RIO's patches (patches/gtk3/3.24.52, LGPL as GTK): a changed
# patch is a new stage, so GTK is built again.
gtk_patches_hash=$(cat "$root"/patches/gtk3/3.24.52/*.patch | sha256sum | cut -c1-12)

# A host wayland-scanner of the same version, for the cross build and GTK's
# protocol code (upstream's own scanner, against the host tools' expat).
build_wlscanner() {
	unpack wayland-1.26.0.tar.xz wayland-host
	PKG_CONFIG_PATH="$hosttools/lib/pkgconfig:$hosttools/lib64/pkgconfig" meson setup build --prefix="$hosttools" \
		--libdir=lib -Dlibraries=false -Dscanner=true -Dtests=false -Ddocumentation=false -Ddtd_validation=false \
		> setup.log 2>&1 || { tail -30 setup.log; fail "wayland scanner setup"; }
	ninja -C build install > build.log 2>&1 || { tail -20 build.log; fail "wayland scanner build"; }
}

build_wayland() {
	unpack wayland-1.26.0.tar.xz wayland
	for f in $wayland_rio; do
		cp "$root/third_party/c/wayland/src/$f" src/
	done
	sed -i "s/^\t\t\t'connection.c',\$/\t\t\t'connection.c',\n\t\t\t'rio-port.c',\n\t\t\t'rio-transport.c',/" src/meson.build
	grep -q "'rio-transport.c'" src/meson.build || fail "wayland: RIO's transport not in the build"
	meson_gtk -Dlibraries=true -Dscanner=false -Dtests=false -Ddocumentation=false -Ddtd_validation=false
}

build_wlprotocols() {
	unpack wayland-protocols-1.50.tar.xz wayland-protocols
	meson_gtk -Dtests=false
}

# The keyboard descriptions (HPND, X11, MIT: data, no code) under
# /usr/share/X11/xkb: GDK builds a default keymap from their rules before the
# compositor's arrives, and stops without them.
build_xkbconfig() {
	unpack xkeyboard-config-2.47.tar.xz xkeyboard-config
	meson_gtk -Dxorg-rules-symlinks=false -Dcompat-rules=true
}

# Only the Wayland backend; no X11, no printing but to a file, no
# accessibility bus, no introspection.
build_gtk3() {
	unpack gtk-3.24.52.tar.xz gtk3
	for p in "$root"/patches/gtk3/3.24.52/*.patch; do
		patch -p1 --forward --quiet < "$p" || fail "gtk3: $(basename "$p") did not apply"
	done
	meson_gtk -Dx11_backend=false -Dwayland_backend=true -Dbroadway_backend=false -Dwin32_backend=false \
		-Dquartz_backend=false -Dprint_backends=file -Dcolord=no -Dintrospection=false -Ddemos=true \
		-Dexamples=false -Dtests=false -Dinstalled_tests=false -Dgtk_doc=false -Dman=false -Dtracker3=false \
		-Dcloudproviders=false -Dprofiler=false
}

[ -e "$staging/usr/lib/libffi.so" ] || fail "no libffi in $staging: run tools/toolchain/build_media_musl.sh"
fetch_and_check
mkdir -p "$work" "$staging"
write_gtk_cross
write_native_file
PATH="$hosttools/bin:$PATH" # the host wayland-scanner, once built, for GTK's protocol code
run_stages pcre2:10.50 glib:2.90.3 pixman:0.46.4 libpng:1.6.59 fontconfig:2.18.4 cairo:1.18.6 pango:1.58.3 \
	gdkpixbuf:2.44.8 atk:2.38.0 eglheaders:26.3.2 epoxy:1.5.10-egl xkbcommon:1.13.3 wlscanner:1.26.0 "wayland:1.26.0-rio-$wayland_rio_hash" \
	wlprotocols:1.50 xkbconfig:2.47 "gtk3:3.24.52-rio-$gtk_patches_hash"
for lib in libglib-2.0 libgobject-2.0 libgio-2.0 libpixman-1 libpng16 libfontconfig libcairo libpango-1.0 \
	libpangocairo-1.0 libgdk_pixbuf-2.0 libatk-1.0 libepoxy libxkbcommon libwayland-client libwayland-cursor \
	libwayland-egl libgdk-3 libgtk-3; do
	kind=$(file -b "$(readlink -f "$staging/usr/lib/$lib.so")")
	case "$kind" in *"shared object"*"RISC-V"*) log "$lib: RISC-V" ;; *) fail "$lib.so: $kind" ;; esac
done
log "staging: $staging"
