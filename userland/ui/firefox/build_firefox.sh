#!/bin/sh
# build_firefox.sh — Firefox for RIO (riscv64 musl), cross-built on the
# workstation, with windows of RIO's own (docs/ui/firefox-port.md, stages 1
# and 2). A recipe, not part of the build: it fetches Firefox's source,
# Alpine's patches and development packages, Node.js and cbindgen from the
# network into the gitignored .cache/ports, and needs no root.
#
#   userland/ui/firefox/build_firefox.sh [fetch|configure|build|package]
#
# With no word it does all four. Hours of compiling the first time; a later
# `build` compiles only what changed. `package` leaves
# .cache/ports/firefox-<version>/obj-rio/dist/firefox, to be copied to /opt/rio/firefox.
#
# For another Firefox release: change `version`, and `alpine` to the Alpine
# branch that ships it (its patches are for that version); then read the
# "Checklist for a new Firefox release" in the document. A release can be
# tried beside the installed one without editing this file: RIO_FIREFOX_VERSION,
# RIO_FIREFOX_APORTS (the aports branch), RIO_FIREFOX_APORT (the package
# there: firefox, firefox-esr), RIO_FIREFOX_PATCHES and RIO_FIREFOX_UNPIN (the
# patches and the vendored crates of that release), RIO_FIREFOX_CBINDGEN and
# RIO_FIREFOX_OWN (libraries built from Firefox's own copies). Each release
# is built in .cache/ports/firefox-<version>.
set -e
version=${RIO_FIREFOX_VERSION:-153.9.0esr}
alpine=v3.23   # the sysroot's libraries; what the board runs Firefox with (/opt/alpine)
aports=${RIO_FIREFOX_APORTS:-master}       # where Alpine's patches for this release are
aport=${RIO_FIREFOX_APORT:-firefox-esr}
node=v22.24.0
# cbindgen: the one the release's taskcluster/kinds/fetch/toolchains.yml names. A later one writes headers 151
# rejects, and 153 refuses anything before 0.29.4: each version is installed in a directory of its own.
cbindgen=${RIO_FIREFOX_CBINDGEN:-0.29.4}

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
ports=$root/.cache/ports
hosttools=$ports/firefox/host   # Node.js, for every release
work=$ports/firefox-$version
src=$work/firefox-${version%esr}   # an esr tarball unpacks without the suffix
objdir=${RIO_FIREFOX_OBJDIR:-obj-rio}   # another name builds beside the installed build (a tuned one, say)
sysroot=$ports/alpine/root
export RUSTUP_HOME=$root/.cache/rust/rustup CARGO_HOME=$root/.cache/rust/cargo
export PATH=$hosttools/cbindgen-$cbindgen/bin:$hosttools/node-$node-linux-x64/bin:$CARGO_HOME/bin:/usr/bin:/bin

# Alpine's patches that a musl riscv64 build needs. Not fix-rust-target:
# it names one Rust target for host and target alike, which a cross-build
# cannot use (rust_target below does it for each).
alpine_patches=${RIO_FIREFOX_PATCHES:-"abseil-cpp fix-fortify-system-wrappers glean-stub lfs64 musl-no-linux-prctl
rust-lto-thin sandbox-sched_setscheduler rustix-statx time64"}
# Vendored crates Alpine's patches (or ours) change: cargo checks each
# file's checksum, so their lists are emptied.
unpinned=${RIO_FIREFOX_UNPIN:-"alsa audio_thread_priority cc rustix wgpu-hal zeitstempel libc glslopt"}
# Libraries this release wants newer than the sysroot's Alpine has, built
# from Firefox's own copies: 153 wants NSS 3.125, Alpine 3.23 has 3.123.
own_libraries=${RIO_FIREFOX_OWN-"nss nspr"}

# The target's libraries and headers: Alpine's, unpacked by its own static
# package tool. The same libraries are what Firefox runs with on the board.
fetch_sysroot() {
    repo=https://dl-cdn.alpinelinux.org/alpine/$alpine
    mkdir -p "$ports/alpine/tool" && cd "$ports/alpine"
    if [ ! -x tool/sbin/apk.static ]; then
        apk=$(curl -s "$repo/main/x86_64/" | grep -oE 'apk-tools-static-[^"]*\.apk' | head -1)
        curl -s -o apk-static.apk "$repo/main/x86_64/$apk" && tar -xzf apk-static.apk -C tool 2>/dev/null
    fi
    [ -d root ] || init=--initdb
    tool/sbin/apk.static --arch riscv64 --root "$sysroot" $init --usermode --no-scripts --allow-untrusted \
        -X "$repo/main" -X "$repo/community" add firefox font-dejavu gtk+3.0-dev alsa-lib-dev dbus-dev \
        hunspell-dev icu-dev libevent-dev libffi-dev libjpeg-turbo-dev libnotify-dev libogg-dev libtheora-dev \
        libvorbis-dev libvpx-dev libwebp-dev libxcomposite-dev libxt-dev mesa-dev nspr-dev nss-dev pipewire-dev \
        pulseaudio-dev g++ musl-dev linux-headers zlib-dev pixman-dev libstdc++-dev ffmpeg-dev
}

fetch_tools() {
    mkdir -p "$hosttools" "$work" && cd "$hosttools"
    [ -d "node-$node-linux-x64" ] ||
        { curl -s -o node.tar.xz "https://nodejs.org/dist/$node/node-$node-linux-x64.tar.xz" && tar -xJf node.tar.xz; }
    [ "$(cbindgen --version 2>/dev/null)" = "cbindgen $cbindgen" ] ||
        cargo install --locked --force --root "$hosttools/cbindgen-$cbindgen" --version "$cbindgen" cbindgen
}

# Clears a vendored crate's file checksums, for a crate a patch changes.
unpin() {
    [ ! -f "$src/third_party/rust/$1/.cargo-checksum.json" ] ||
        sed -i 's/\("files":{\)[^}]*/\1/' "$src/third_party/rust/$1/.cargo-checksum.json"
}

# The Rust targets, named: rustc lists triplets rust.configure cannot all map.
rust_target() {
    python3 - "$src/build/moz.configure/rust.configure" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
if "RIO_RUST_TARGET" not in s:
    s = s.replace("def detect_rustc_target(", '@imports("os")\ndef detect_rustc_target(', 1)
    old = "    rustc_target = find_candidate(candidates)"
    assert s.count(old) == 1
    s = s.replace(old, '''    rustc_target = os.environ.get(
        "RIO_RUST_TARGET" if host_or_target.cpu == "riscv64" else "RIO_RUST_HOST"
    ) or find_candidate(candidates)''')
    open(p, "w").write(s)
PY
}

# glibc 2.43 has C23's once_flag and call_once in <stdlib.h>; the shader
# optimiser's own (it is built for the host) must not meet them by name.
host_once_flag() {
    python3 - "$src/third_party/rust/glslopt/glsl-optimizer/include/c11/threads_posix.h" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
if "glslopt_once_flag" not in s:
    old = "/*---------------------------- types ----------------------------*/"
    assert s.count(old) == 1
    s = s.replace(old, "#undef ONCE_FLAG_INIT\n#define ONCE_FLAG_INIT PTHREAD_ONCE_INIT\n"
                  "#define once_flag glslopt_once_flag\n#define call_once glslopt_call_once\n\n" + old)
    open(p, "w").write(s)
PY
}

# Fonts for the scripts Inter has no letters of (Chinese, Japanese, Korean,
# Arabic, Hebrew, Indic, Thai, Georgian, Armenian): Noto Sans, regular and
# bold only, from Alpine's packages (SIL Open Font License; fetched, never
# committed). 737 files and 176 MiB come; 19 files and 40 MiB are kept, as
# every font file is opened at a program's start. The step prints where they
# are; they go to the board's /usr/share/fonts/noto.
fetch_fonts() {
    repo=https://dl-cdn.alpinelinux.org/alpine/$alpine
    cd "$ports/alpine" && rm -rf fonts-root "$work/fonts"
    tool/sbin/apk.static --arch riscv64 --root "$ports/alpine/fonts-root" --initdb --usermode --no-scripts \
        --allow-untrusted -X "$repo/main" -X "$repo/community" add --no-cache font-noto-cjk font-noto-arabic \
        font-noto-hebrew font-noto-devanagari font-noto-thai font-noto-bengali font-noto-tamil font-noto-georgian \
        font-noto-armenian >/dev/null
    mkdir -p "$work/fonts/noto"
    for f in fonts-root/usr/share/fonts/noto/NotoSans*-Regular.* fonts-root/usr/share/fonts/noto/NotoSans*-Bold.*; do
        case $f in *UI-* | *Looped* | *Condensed*) ;; *) cp "$f" "$work/fonts/noto/" ;; esac
    done
    echo "$work/fonts/noto"
}

fetch_source() {
    mkdir -p "$work/alpine-patches" && cd "$work"
    [ -f "firefox-$version.source.tar.xz" ] || curl -s -C - -o "firefox-$version.source.tar.xz" \
        "https://ftp.mozilla.org/pub/firefox/releases/$version/source/firefox-$version.source.tar.xz"
    [ -d "$src" ] && return 0
    tar -xJf "firefox-$version.source.tar.xz"
    for p in $alpine_patches; do
        curl -s -o "alpine-patches/$p.patch" \
            "https://gitlab.alpinelinux.org/alpine/aports/-/raw/$aports/community/$aport/$p.patch"
        (cd "$src" && patch -p1 -s -N < "$work/alpine-patches/$p.patch")
    done
    for crate in $unpinned; do unpin "$crate"; done
    rust_target
    host_once_flag
}

# RIO's own: the window client beside the headless widget, and the widget's
# patch. Done at every build, so an edit here reaches the tree.
rio_windows() {
    cp "$here/src/rio_window.c" "$here/src/rio_window.h" "$root/userland/ui/protocol/window_proto.h" \
        "$root/userland/ui/protocol/clipboard.c" "$root/userland/ui/protocol/clipboard.h" "$src/widget/headless/"
    # Applied already (it comes off cleanly): nothing to do. Else it must go on
    # whole. `patch -N` alone put a hunk on twice when a patched file had been
    # edited by hand since (2026-12-25).
    for p in "$here"/patches/*.patch; do
        (cd "$src" && patch -p1 -s -R --dry-run < "$p" >/dev/null 2>&1) && continue
        (cd "$src" && patch -p1 -s < "$p") || { echo "build_firefox: $p does not apply" >&2; return 1; }
    done
}

mozconfig() {
    cat > "$work/mozconfig-rio" <<MOZ
ac_add_options --disable-bootstrap
ac_add_options --disable-cargo-incremental
ac_add_options --disable-crashreporter
ac_add_options --disable-debug
ac_add_options --disable-debug-symbols
ac_add_options --disable-install-strip
ac_add_options --disable-jemalloc
ac_add_options --disable-strip
ac_add_options --disable-tests
ac_add_options --disable-updater
ac_add_options --disable-profiling
ac_add_options --enable-js-shell
ac_add_options --without-wasm-sandboxed-libraries
ac_add_options --enable-alsa
ac_add_options --enable-dbus
ac_add_options --enable-default-toolkit=cairo-gtk3-wayland
ac_add_options --enable-linker=lld
ac_add_options --enable-optimize="-O2"
ac_add_options --enable-pulseaudio
ac_add_options --enable-release
ac_add_options --enable-system-pixman
ac_add_options --with-system-ffi
ac_add_options --with-system-jpeg
ac_add_options --with-system-libevent
ac_add_options --with-system-libvpx
ac_add_options --with-system-nspr
ac_add_options --with-system-nss
ac_add_options --with-system-png
ac_add_options --with-system-webp
ac_add_options --with-system-zlib
ac_add_options --prefix=/usr
ac_add_options --with-libclang-path=/usr/lib64
ac_add_options --target=riscv64-alpine-linux-musl
ac_add_options --with-sysroot=$sysroot
mk_add_options MOZ_OBJDIR=$work/$objdir
MOZ
    for lib in $own_libraries; do
        sed -i "/--with-system-$lib\$/d" "$work/mozconfig-rio"
    done
}

environment() {
    export MOZCONFIG=$work/mozconfig-rio MOZBUILD_STATE_PATH=$work/mozbuild
    export MOZ_NOSPAM=1 SHELL=/bin/sh USE_SHORT_LIBNAME=1
    export CC="clang --target=riscv64-alpine-linux-musl" CXX="clang++ --target=riscv64-alpine-linux-musl"
    export HOST_CC=clang HOST_CXX=clang++
    export PKG_CONFIG_SYSROOT_DIR=$sysroot PKG_CONFIG_LIBDIR=$sysroot/usr/lib/pkgconfig:$sysroot/usr/share/pkgconfig
    # RIO_FIREFOX_CFLAGS and RIO_FIREFOX_RUSTFLAGS add to these, for a build tuned for the board's core
    # (docs/ui/firefox-optimisation-plan.md): "-mcpu=sifive-u74" and "-C target-cpu=sifive-u74".
    export RUSTFLAGS="-C target-feature=-crt-static ${RIO_FIREFOX_RUSTFLAGS:-}"
    export CFLAGS="-g0 -O2 ${RIO_FIREFOX_CFLAGS:-}"
    export CXXFLAGS="-g0 -O2 ${RIO_FIREFOX_CFLAGS:-} -Wno-deprecated-builtins -Wno-deprecated-declarations"
    # What is compiled for this machine (build scripts' helpers) must not get the board's flags: Rust's `cc`
    # falls back to CFLAGS for the host unless the host has its own.
    export HOST_CFLAGS="-O2" HOST_CXXFLAGS="-O2"
    export LDFLAGS="-Wl,-rpath,/opt/rio/firefox"
    export RIO_RUST_HOST=x86_64-unknown-linux-gnu RIO_RUST_TARGET=riscv64gc-unknown-linux-musl
}

# mach runs on Python 3.12 at most (its own check, in `mach`).
mach() {
    (cd "$src" && python3.12 ./mach "$@")
}

step=${1:-all}
case $step in
fetch | all) fetch_sysroot && fetch_tools && fetch_source ;;
fonts) fetch_fonts ;;
esac
case $step in
configure | all) rio_windows && mozconfig && environment && mach configure ;;
esac
case $step in
build | all) rio_windows && mozconfig && environment && mach build ;;
esac
case $step in
# The tree as it stands, sources and patch left alone: for trying a change to
# the widget by hand before the patch is made again from it.
rebuild) mozconfig && environment && mach build ;;
esac
case $step in
package | all) environment && mach package && echo "$work/$objdir/dist/firefox" ;;
esac
