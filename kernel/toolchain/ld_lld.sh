#!/bin/sh
# ld_lld.sh — the kernel's linker: the first lld this host has.
#
# The build machines differ: Fedora 44 ships lld as /usr/bin/ld.lld (22),
# Fedora 43 hosts here have only a versioned /usr/bin/ld.lld-19 (from llvm19)
# and installing a newer lld needs root. Naming one path in paths.bzl built on
# one machine and failed on the other, so the toolchain points clang's
# --ld-path here and this picks: the unversioned ld.lld first (what the host
# keeps current), then the newest versioned one. Any lld from 19 up links this
# kernel (measured: clang 21 objects with lld 19; clang 22 with lld 22).
for ld in /usr/bin/ld.lld /usr/bin/ld.lld-23 /usr/bin/ld.lld-22 /usr/bin/ld.lld-21 /usr/bin/ld.lld-20 /usr/bin/ld.lld-19; do
    if [ -x "$ld" ]; then
        exec "$ld" "$@"
    fi
done
echo "ld_lld.sh: no ld.lld on this host (dnf install lld)" >&2
exit 127
