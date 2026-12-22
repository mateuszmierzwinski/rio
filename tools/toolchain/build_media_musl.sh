#!/bin/sh
# build_media_musl.sh — the media and desktop stack, cross-built against musl (plans E3.4, E4.8, E4.9).
#
#   tools/toolchain/build_media_musl.sh            # every stage not yet built
#
# Into the B5 staging tree (tools/toolchain/build_userland_musl.sh first: zlib
# comes from there): RIO's libpulse (userland/soundd/pulse), then freetype,
# fribidi and harfbuzz (GTK's text stack too, E4.9), libass, FFmpeg,
# libplacebo and mpv, which plays through libpulse onto soundd (E3.4's
# done-when). FFmpeg and mpv are built LGPL (no --enable-gpl, -Dgpl=false):
# nothing GPL goes onto the board. These are third-party programs built from
# fetched sources; none of their code enters the repository.
#
# Sources are pinned by sha256. Signatures checked when the pins were taken
# (2026-12-21):
#   freetype 2.15.0  Werner Lemberg     E306 7470 7856 409F F194 8010 BE6C 3AAC 63AD 8E3F
#   libass 0.17.5    Oneric             5EE6 3F2A 71BF 132C FE35 67E1 DFFE 615F 2824 C720
#   FFmpeg 9.1       FFmpeg release key FCF9 86EA 15E6 E293 A564 4F10 B432 2F04 D676 58D8
# fribidi, harfbuzz, fast_float, libplacebo, mpv and libffi publish no signatures: their
# release archives from GitHub over HTTPS, pinned.
set -eu

me=build_media_musl

pins() {
	cat <<'PINS'
freetype-2.15.0.tar.xz 93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5 https://download.savannah.gnu.org/releases/freetype/freetype-2.15.0.tar.xz
fribidi-1.0.18.tar.xz 1de5e8073d035388b71d0b2d452b1da1f8caeea8a7702997b401fe1b6250727f https://github.com/fribidi/fribidi/releases/download/v1.0.18/fribidi-1.0.18.tar.xz
harfbuzz-15.2.0.tar.xz e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz
libass-0.17.5.tar.xz 2dca25c0e0c837ddf00b52011b3f82cac1e4ddd3ad018227806b0c2288864acc https://github.com/libass/libass/releases/download/0.17.5/libass-0.17.5.tar.xz
ffmpeg-9.1.tar.xz 1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433 https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz
fast_float-9.0.1.tar.gz d17f29096a4a05562eff5f9480deac1173ba860c39c44e46e974de7536a5ae8c https://github.com/fastfloat/fast_float/archive/refs/tags/v9.0.1.tar.gz
libplacebo-7.387.0.tar.gz f9e62d3774a9c4cfd198ec3abaa88294aaade2e31c04d5ab02bcf4abc98b1df5 https://github.com/haasn/libplacebo/archive/refs/tags/v7.387.0.tar.gz
mpv-0.42.0.tar.gz bcfebbfa2b65a6d88dc97ea18117831072373e38b5785a2afb874ed4df5070dd https://github.com/mpv-player/mpv/archive/refs/tags/v0.42.0.tar.gz
libffi-3.8.3.tar.gz ec4eced49619165c5a18a66b00a0a501250e74eb1b0e7b6547c8beabf95a98e2 https://github.com/libffi/libffi/releases/download/v3.8.3/libffi-3.8.3.tar.gz
PINS
}

# shellcheck source=tools/toolchain/musl_cross_common.sh
. "$(dirname "$0")/musl_cross_common.sh"

# RIO's own libpulse, rebuilt whenever its sources change (the stage's version
# is their hash).
pulse_version() {
	cat "$root"/userland/soundd/pulse/src/* "$root"/userland/soundd/pulse/include/pulse/* \
		"$root"/userland/soundd/pulse/libpulse.map "$root"/userland/soundd/src/stream_client.* \
		"$root"/userland/soundd/src/streams.h | sha256sum | cut -c1-12
}

build_pulse() {
	"$root/userland/soundd/pulse/build_board.sh" -stage "$staging" "$work/pulse" >/dev/null
}

build_freetype() {
	unpack freetype-2.15.0.tar.xz freetype
	meson_cross -Dzlib=enabled -Dbrotli=disabled -Dbzip2=disabled -Dpng=disabled -Dharfbuzz=disabled \
		-Dtests=disabled
}

build_fribidi() {
	unpack fribidi-1.0.18.tar.xz fribidi
	meson_cross -Ddocs=false -Dbin=false -Dtests=false
}

build_harfbuzz() {
	unpack harfbuzz-15.2.0.tar.xz harfbuzz
	meson_cross --auto-features=disabled -Dfreetype=enabled -Dtests=disabled -Ddocs=disabled \
		-Dutilities=disabled -Dbenchmark=disabled -Dintrospection=disabled
}

build_libass() {
	unpack libass-0.17.5.tar.xz libass
	meson_cross -Dfontconfig=disabled -Ddirectwrite=disabled -Dcoretext=disabled -Dasm=disabled \
		-Dlibunibreak=disabled -Drequire-system-font-provider=false -Dtest=disabled -Dcompare=disabled \
		-Dprofile=disabled -Dfuzz=disabled -Dcheckasm=disabled
}

# FFmpeg's own configure, LGPL: no --enable-gpl, nothing nonfree, nothing
# found on the host by itself (--disable-autodetect).
build_ffmpeg() {
	unpack ffmpeg-9.1.tar.xz ffmpeg
	PKG_CONFIG_LIBDIR="$staging/usr/lib/pkgconfig" PKG_CONFIG_SYSROOT_DIR="$staging" ./configure \
		--enable-cross-compile --arch=riscv64 --target-os=linux --cross-prefix="$host-" \
		--sysroot="$staging" --prefix=/usr --enable-shared --disable-static --disable-programs \
		--disable-doc --disable-debug --disable-autodetect --enable-zlib --enable-pthreads \
		--pkg-config=pkg-config > configure.log 2>&1 || { tail -20 configure.log; fail "ffmpeg configure"; }
	grep -q 'License: LGPL' configure.log || fail "ffmpeg would not be LGPL: $(grep License configure.log)"
	make -j "$jobs" > build.log 2>&1 || { grep -E 'error' build.log | head -20; fail "ffmpeg build"; }
	make install DESTDIR="$staging" >/dev/null
}

build_fastfloat() {
	unpack fast_float-9.0.1.tar.gz fast_float
	mkdir -p "$staging/usr/include"
	cp -r include/fast_float "$staging/usr/include/"
}

# libplacebo with no GPU api: mpv needs it for its renderer's CPU-side parts;
# the GPU comes later (plan E4).
build_libplacebo() {
	unpack libplacebo-7.387.0.tar.gz libplacebo
	meson_cross -Dvulkan=disabled -Dopengl=disabled -Dd3d11=disabled -Dglslang=disabled -Dshaderc=disabled \
		-Dlcms=disabled -Dlibdovi=disabled -Ddemos=false -Dtests=false -Dunwind=disabled -Dxxhash=disabled
}

# mpv LGPL, the command-line player, audio through PulseAudio's API (ours).
build_mpv() {
	unpack mpv-0.42.0.tar.gz mpv
	meson_cross --auto-features=disabled -Dgpl=false -Dcplayer=true -Dlibmpv=false -Dpulse=enabled \
		-Dzlib=enabled -Diconv=enabled -Dgl=disabled -Dmanpage-build=disabled -Dhtml-build=disabled -Dpdf-build=disabled
}

# libffi (MIT): libwayland calls its handlers through it (E4.8), glib too (E4.9).
build_libffi() {
	unpack libffi-3.8.3.tar.gz libffi
	./configure --host=$host --prefix=/usr --enable-shared --enable-static --disable-docs \
		--disable-multi-os-directory CC="$host-gcc" CFLAGS="-O2" > configure.log 2>&1 || { tail -20 configure.log; fail "libffi configure"; }
	make -j "$jobs" > build.log 2>&1 || { tail -20 build.log; fail "libffi build"; }
	make install DESTDIR="$staging" >/dev/null
}

# check_media verifies the player is RISC-V, linked against musl's loader, and
# that every library it needs is in the staging tree or the toolchain.
check_media() {
	kind=$(file -b "$staging/usr/bin/mpv")
	case "$kind" in *"RISC-V"*"interpreter /lib/ld-musl-riscv64"*) ;; *) fail "mpv: $kind" ;; esac
	for need in $("$host-readelf" -d "$staging/usr/bin/mpv" | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p'); do
		[ -e "$staging/usr/lib/$need" ] || [ -e "$tc/$host/lib/$need" ] || fail "mpv needs $need, which is nowhere"
		log "mpv needs $need"
	done
}

[ -e "$staging/usr/lib/libz.so" ] || fail "no zlib in $staging: run tools/toolchain/build_userland_musl.sh"
fetch_and_check
mkdir -p "$work" "$staging"
run_stages "pulse:$(pulse_version)" freetype:2.15.0 fribidi:1.0.18 harfbuzz:15.2.0 libass:0.17.5 ffmpeg:9.1 \
	fastfloat:9.0.1 libplacebo:7.387.0 mpv:0.42.0 libffi:3.8.3
check_media
log "staging: $staging"
