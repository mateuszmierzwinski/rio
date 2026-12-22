#!/bin/sh
# build_gtk_musl.sh — GTK3's stack, cross-built against musl (plan E4.9).
#
#   tools/toolchain/build_gtk_musl.sh            # every stage not yet built
#
# Into the B5 staging tree, after build_userland_musl.sh (zlib, expat) and
# build_media_musl.sh (freetype, fribidi, harfbuzz, libffi): pcre2, glib,
# pixman, libpng, fontconfig, cairo, pango, gdk-pixbuf, atk, libepoxy and
# libxkbcommon. GTK itself follows once its Wayland client library is RIO's
# (E4.8). Third-party libraries built from fetched sources; none of their code
# enters the repository. glib's code generators run on the host (the host's
# own glib tools, named in a cross file of this script's).
#
# Sources are pinned by sha256. Checked when the pins were taken (2026-12-22):
# glib, pango, gdk-pixbuf, atk (GNOME's published sha256sums), cairo
# and fontconfig (their sha256sums), pixman (its sha512); pcre2's signature,
# Nicholas Wilson BACF 71F1 0404 D576 1C09 D392 021D E40B FB63 B406. libpng,
# libepoxy and libxkbcommon: their release archives over HTTPS, pinned.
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

# meson_gtk: meson_cross, through the cross file above.
meson_gtk() {
	PKG_CONFIG_SYSROOT_DIR="$staging" meson setup build --cross-file "$gtk_cross" \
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

build_epoxy() {
	unpack libepoxy-1.5.10.tar.gz libepoxy
	meson_gtk -Dglx=no -Degl=no -Dx11=false -Dtests=false -Ddocs=false
}

build_xkbcommon() {
	unpack libxkbcommon-1.13.3.tar.gz libxkbcommon
	meson_gtk -Denable-x11=false -Denable-wayland=false -Denable-docs=false -Denable-tools=false \
		-Denable-xkbregistry=false -Dxkb-config-root=/usr/share/X11/xkb
}

[ -e "$staging/usr/lib/libffi.so" ] || fail "no libffi in $staging: run tools/toolchain/build_media_musl.sh"
fetch_and_check
mkdir -p "$work" "$staging"
write_gtk_cross
run_stages pcre2:10.50 glib:2.90.3 pixman:0.46.4 libpng:1.6.59 fontconfig:2.18.4 cairo:1.18.6 pango:1.58.3 \
	gdkpixbuf:2.44.8 atk:2.38.0 epoxy:1.5.10 xkbcommon:1.13.3
for lib in libglib-2.0 libgobject-2.0 libgio-2.0 libpixman-1 libpng16 libfontconfig libcairo libpango-1.0 \
	libpangocairo-1.0 libgdk_pixbuf-2.0 libatk-1.0 libepoxy libxkbcommon; do
	kind=$(file -b "$(readlink -f "$staging/usr/lib/$lib.so")")
	case "$kind" in *"shared object"*"RISC-V"*) log "$lib: RISC-V" ;; *) fail "$lib.so: $kind" ;; esac
done
log "staging: $staging"
