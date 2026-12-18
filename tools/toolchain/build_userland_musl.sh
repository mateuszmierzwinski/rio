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
# B5.1: zlib, expat and zstd, static and shared. Sources are pinned by sha256
# and their release signatures were checked when the pins were taken:
#   zlib 1.4      — Mark Adler          5ED4 6A67 21D3 6558 7791 E2AA 783F CD8E 58BC AFBA
#   expat 2.11.0  — Sebastian Pipping   3176 EF7D B236 7F1F CA4F 306B 1F9B 0E90 9AF3 7285
#   zstd 1.6.0    — Zstandard release   4EF4 AC63 455F C9F4 545D 9B7D EF8F E995 28B5 2FFD
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
tc="$root/.cache/toolchains/riscv64-linux-musl"
base="$root/.cache/b5"
src="$base/src"
work="$base/build"
staging="$base/staging"
host=riscv64-linux-musl
jobs=$(nproc)

log() { echo "build_userland_musl: $*"; }
fail() { log "$*"; exit 1; }

# pins: one "file sha256 url" per line.
pins() {
	cat <<'PINS'
zlib-1.4.tar.xz 4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c https://zlib.net/zlib-1.4.tar.xz
expat-2.11.0.tar.xz 61e7614b602201c28a189dafee78f5bceaee192bbde46a930752ff09cf5542fa https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.xz
zstd-1.6.0.tar.gz 2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8 https://github.com/meta/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz
PINS
}

# fetch_and_check downloads what is missing and refuses a wrong hash.
fetch_and_check() {
	mkdir -p "$src"
	pins | while read -r file sum url; do
		[ -f "$src/$file" ] || curl -sfL -o "$src/$file" "$url" || fail "cannot fetch $url"
		got=$(sha256sum "$src/$file" | cut -d' ' -f1)
		[ "$got" = "$sum" ] || fail "$file: sha256 $got, pinned $sum"
	done
}

# unpack extracts one tarball into a fresh directory under $work and enters it.
unpack() {
	rm -rf "${work:?}/$2"
	mkdir -p "$work/$2"
	tar -C "$work/$2" --strip-components=1 -xf "$src/$1"
	cd "$work/$2"
}

have() { grep -qx "stage $1 $2" "$staging/.stages" 2>/dev/null; }
done_stage() { echo "stage $1 $2" >> "$staging/.stages"; }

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

# check_libs verifies each library is there static and shared, for riscv64.
check_libs() {
	for lib in libz libexpat libzstd; do
		[ -f "$staging/usr/lib/$lib.a" ] || fail "$lib.a missing"
		so=$(readlink -f "$staging/usr/lib/$lib.so")
		kind=$(file -b "$so")
		case "$kind" in *"shared object"*"RISC-V"*) ;; *) fail "$lib.so is not a RISC-V shared object: $kind" ;; esac
		log "$lib: $(basename "$so"), $lib.a"
	done
}

[ -x "$tc/bin/$host-gcc" ] || fail "no toolchain at $tc: run tools/toolchain/build_musl_cross.sh"
PATH="$tc/bin:$PATH"
export PATH
fetch_and_check
mkdir -p "$work" "$staging"
for stage in zlib:1.4 expat:2.11.0 zstd:1.6.0; do
	name=${stage%%:*}
	version=${stage#*:}
	if have "$name" "$version"; then
		log "$name $version already built"
		continue
	fi
	log "$name $version"
	"build_$name"
	done_stage "$name" "$version"
done
check_libs
log "staging: $staging"
