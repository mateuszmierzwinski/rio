#!/bin/sh
# fetch_aic8800.sh — the firmware of the AICSemi AIC8800 USB Wi-Fi adapter (plan K10.6).
#
# AICSemi's firmware comes inside its driver package and carries no licence
# of its own there (the packager's blanket line says GPL-2 for the whole
# source directory; nothing from AICSemi says how the binaries may be passed
# on). So it never enters this MIT tree: it is fetched into firmware/
# (gitignored) from a pinned commit and checked against pinned sha256 sums.
#
# One more file is MADE here, not fetched: rom_fix_u03_20.bin. A chip of the
# third revision, sub-revision 0x20, wants fourteen words of AICSemi's code
# in its memory to mend its boot ROM, and those words exist only as a table
# in the driver's source. They are code and not RIO's, so they are read out
# of the fetched source on this machine into a file beside the firmware, and
# appear nowhere in this repository.
#
#   tools/firmware/fetch_aic8800.sh          # idempotent
set -eu

COMMIT=d0b8883ce132d1d80b81ba1677a62ddf1f1d2cd9   # radxa-pkg/aic8800, 2026-12
BASE="https://raw.githubusercontent.com/radxa-pkg/aic8800/$COMMIT/src/USB/driver_fw"
SOURCE=drivers/aic8800/aic_load_fw/aicwf_usb.c
SUMS="a5d142031150b33771ec80772b1e7c96d57a1c7dccc8151a4f729408d7bd0f57  fmacfw.bin
1a54cd5f56552b1df20ae20377194ea1e0b1c6e65df8873c3d6a5ab0f4760828  fw_adid.bin
6c7cc9d899d2a4e5b91b0f009aa6679498131adc27d220b96ec162536370a190  fw_adid_u03.bin
d9e164c90fd76f767bb7f5d5041a1e0f7b69096d7a408ff605920f909207ee14  fw_patch.bin
5f024e0b80802a30797d5afb3d06e3a8d02efe74d7ed0f7d4ee807093a579067  fw_patch_u03.bin
38d572126d767d2fe34b011076675195ddcb108c67dbaca0c14dbc9dc9617964  fw_patch_table.bin
0b1f6c1f1c845e3b0665a1bd1a5cd433d55bd24b79a86bbb6b06c8446453e1a1  fw_patch_table_u03.bin"

root=$(cd "$(dirname "$0")/../.." && pwd)
dest="$root/firmware/aic8800"
mkdir -p "$dest"

# fetch <path under BASE> <local path>
fetch() {
	curl -sSfL -o "$2.tmp" "$BASE/$1"
	mv "$2.tmp" "$2"
}

echo "$SUMS" | while read -r sum name; do
	[ -f "$dest/$name" ] || fetch "fw/aic8800/$name" "$dest/$name"
	got=$(sha256sum "$dest/$name" | cut -d' ' -f1)
	[ "$got" = "$sum" ] || { echo "fetch_aic8800: $name: sha256 $got, expected $sum" >&2; exit 1; }
done

# The mending words: the table's rows whose address is in the chip's memory
# at 0x0019B8xx, in the order they stand, each word little-endian.
if [ ! -f "$dest/rom_fix_u03_20.bin" ]; then
	fetch "$SOURCE" "$dest/source.tmp.c"
	sed -n 's/^ *{0x0019B8[0-9A-Fa-f]*, *0x\([0-9A-Fa-f]\{8\}\)}.*/\1/p' "$dest/source.tmp.c" |
		while read -r w; do
			printf "\\x$(echo "$w" | cut -c7-8)\\x$(echo "$w" | cut -c5-6)\\x$(echo "$w" | cut -c3-4)\\x$(echo "$w" | cut -c1-2)"
		done > "$dest/rom_fix_u03_20.bin.tmp"
	rm -f "$dest/source.tmp.c"
	[ "$(wc -c < "$dest/rom_fix_u03_20.bin.tmp")" -eq 56 ] || { echo "fetch_aic8800: the mending words were not found as expected" >&2; exit 1; }
	mv "$dest/rom_fix_u03_20.bin.tmp" "$dest/rom_fix_u03_20.bin"
fi
echo "fetch_aic8800: $dest ok (commit $COMMIT)"
