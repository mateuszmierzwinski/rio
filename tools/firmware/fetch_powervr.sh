#!/bin/sh
# fetch_powervr.sh — the PowerVR BXE-4-32 firmware for the GPU bring-up (plan A4.1).
#
# Imagination's firmware is under its own binary licence (LICENSE.powervr,
# "Redistributable"), so it never enters this MIT tree: it is fetched into
# firmware/ (gitignored) with its licence and WHENCE, at a pinned commit, and
# checked against pinned sha256 sums (docs/gpu/versions.md, Firmware).
#
#   tools/firmware/fetch_powervr.sh          # idempotent
set -eu

COMMIT=8a58f81883f7be458daa34e418cc4079f995b279   # imagination/linux-firmware, branch powervr, 2026-04-15
BASE="https://gitlab.freedesktop.org/imagination/linux-firmware/-/raw/$COMMIT"
FW=powervr/rogue_36.50.54.182_v1.fw
FW_SHA256=59127d3a02e48876310a520b7dc355f7430d3748d2940caaa33f39237d517abb
LICENSE_SHA256=1c9aa6bd6703a7ce1cdb879542fa1d8aca115a327bd819b193c971de9c53f402

root=$(cd "$(dirname "$0")/../.." && pwd)
dest="$root/firmware"
mkdir -p "$dest/powervr"

# fetch <path in repo> <local path>
fetch() {
	curl -sSfL -o "$2.tmp" "$BASE/$1"
	mv "$2.tmp" "$2"
}

# verify <file> <sha256>
verify() {
	got=$(sha256sum "$1" | cut -d' ' -f1)
	[ "$got" = "$2" ] || { echo "fetch_powervr: $1: sha256 $got, expected $2" >&2; exit 1; }
}

[ -f "$dest/$FW" ] || fetch "$FW" "$dest/$FW"
[ -f "$dest/LICENSE.powervr" ] || fetch LICENSE.powervr "$dest/LICENSE.powervr"
[ -f "$dest/WHENCE.upstream" ] || fetch WHENCE "$dest/WHENCE.upstream"
verify "$dest/$FW" "$FW_SHA256"
verify "$dest/LICENSE.powervr" "$LICENSE_SHA256"
echo "fetch_powervr: $dest/$FW ok (commit $COMMIT)"
