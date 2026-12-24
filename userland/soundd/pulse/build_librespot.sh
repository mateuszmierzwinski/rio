#!/bin/sh
# build_librespot.sh — librespot (MIT, github.com/librespot-org/librespot) for
# the board, against RIO's libpulse (plan E3.4). A recipe, not part of the
# build: it fetches librespot's source and its crates from the network into
# the gitignored .cache, and needs the user-local Rust toolchain
# (.cache/rust, the riscv64gc-unknown-linux-musl target), the board's C
# cross-compiler, and on the host cmake, clang's libclang and `bindgen`
# (cargo install --locked bindgen-cli, into the same .cache/rust).
#
#   userland/soundd/pulse/build_librespot.sh
#
# The program is left in .cache/ports/librespot-<version>/target/.../release/librespot,
# linked against libpulse.so.0, libgcc_s.so.1 and musl's libc.so: copy it to
# /usr/bin/librespot (the sound area's policy names that path).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
# 0.8.0: 0.6.0 logs in but loads no track since Spotify changed what it
# answers ("Track should be available, but no alternatives found").
version=v0.8.0
src=$root/.cache/ports/librespot-$version
stage=$root/.cache/ports/pulse-stage
tc=$root/.cache/toolchains/riscv64-linux-musl
export RUSTUP_HOME=$root/.cache/rust/rustup CARGO_HOME=$root/.cache/rust/cargo
export PATH=$CARGO_HOME/bin:$PATH
[ -d "$src" ] || git clone -q --depth 1 --branch "$version" https://github.com/librespot-org/librespot.git "$src"
sh "$here/build_board.sh" -stage "$stage" > /dev/null
export CARGO_TARGET_RISCV64GC_UNKNOWN_LINUX_MUSL_LINKER=$tc/bin/riscv64-linux-musl-gcc
export CC_riscv64gc_unknown_linux_musl=$tc/bin/riscv64-linux-musl-gcc
export AR_riscv64gc_unknown_linux_musl=$tc/bin/riscv64-linux-musl-ar
export PKG_CONFIG_ALLOW_CROSS=1 PKG_CONFIG_PATH=$stage/usr/lib/pkgconfig PKG_CONFIG_SYSROOT_DIR=$stage
# Linked as mpv is, against the shared libpulse: not a static program.
export RUSTFLAGS="-C target-feature=-crt-static -L $stage/usr/lib"
# What librespot's TLS library (aws-lc) needs here: bindings made for RISC-V
# by bindgen with the board's headers; a CMake newer than its project file
# allows; and one warning GCC 15 gives in its self-test, not made an error.
export BINDGEN_EXTRA_CLANG_ARGS="--sysroot=$tc/riscv64-linux-musl --target=riscv64-linux-musl"
export CMAKE_POLICY_VERSION_MINIMUM=3.5
export CFLAGS_riscv64gc_unknown_linux_musl="-Wno-error=unterminated-string-initialization"
# TLS is rustls with Mozilla's root certificates compiled in: the board keeps
# no certificate store of its own for a program to read.
cd "$src"
cargo build --release --target riscv64gc-unknown-linux-musl --no-default-features \
    --features pulseaudio-backend,with-libmdns,rustls-tls-webpki-roots
echo "$src/target/riscv64gc-unknown-linux-musl/release/librespot"
