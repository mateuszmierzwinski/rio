# musl_cross_common.sh — what the musl userland cross-builds share (plans B5,
# E3.4, E4.9): sourced by build_userland_musl.sh and build_media_musl.sh.
#
# Before sourcing, a script sets `me` (its name, for messages) and defines
# `pins` (one "file sha256 url" per line). Sourcing sets the paths below and
# PATH (the B1 toolchain, then the B5 host tools' venv), and fails early if
# either is missing. Everything builds into one staging tree, laid out as the
# board's root: nothing from the build host reaches a target binary.

root=$(cd "$(dirname "$0")/../.." && pwd)
tc="$root/.cache/toolchains/riscv64-linux-musl"
base="$root/.cache/b5"
src="$base/src"
work="$base/build"
hosttools="$base/hosttools"
staging="$base/staging"
host=riscv64-linux-musl
jobs=$(nproc)

log() { echo "$me: $*"; }
fail() { log "$*"; exit 1; }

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

# meson_cross configures, builds and installs the meson project in the
# current directory against the staging tree.
meson_cross() {
	PKG_CONFIG_SYSROOT_DIR="$staging" meson setup build --cross-file "$base/cross/meson-riscv64-musl.ini" \
		--prefix=/usr --libdir=lib --buildtype=release "$@" > setup.log 2>&1 || { tail -30 setup.log; fail "$(basename "$PWD") setup"; }
	ninja -C build -j "$jobs" > build.log 2>&1 || { grep -E 'error' build.log | head -20; tail -5 build.log; fail "$(basename "$PWD") build"; }
	DESTDIR="$staging" ninja -C build install >/dev/null
}

# cmake_cross configures, builds and installs the CMake project in the
# current directory against the staging tree.
cmake_cross() {
	cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$base/cross/riscv64-musl.cmake" \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib "$@" >/dev/null
	ninja -C build -j "$jobs" >/dev/null
	DESTDIR="$staging" ninja -C build install >/dev/null
}

# run_stages builds each "name:version" not yet recorded, by build_<name>.
run_stages() {
	for stage in "$@"; do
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
}

[ -x "$tc/bin/$host-gcc" ] || fail "no toolchain at $tc: run tools/toolchain/build_musl_cross.sh"
venv=${RIO_B5_TOOLS:-$HOME/.cache/rio-b5-tools}
[ -x "$venv/bin/meson" ] || fail "no meson in $venv: run tools/toolchain/setup_b5_host.sh"
PATH="$tc/bin:$venv/bin:$PATH"
export PATH
