#!/bin/bash
# Writes kernel/src/core/bootlogo_art.c from the logo artwork: the boot
# screen's logo for 1080 and for 720 lines (E2.14).
#
#   kernel/scripts/make_bootlogo_art.sh [artwork]
#
# Needs ImageMagick (`magick`). Run it again when the artwork changes, and
# commit what it writes: the build never runs it.
set -euo pipefail
cd "$(dirname "$0")/.."
art="${1:-assets/rio-os-logo.webp}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
bazel build //kernel:bootlogo_pack >/dev/null
pack="$(bazel cquery --output=files //kernel:bootlogo_pack 2>/dev/null | head -1)"
pack="$(cd .. && pwd)/$pack"

# The logo's own pixels (the white around it trimmed), at the width it has on
# the boot screen: 860 of 1920 at 1080 lines, two thirds of that at 720.
for spec in 1080:860 720:573; do
    lines="${spec%%:*}" width="${spec##*:}"
    magick "$art" -background white -alpha remove -fuzz 4% -trim +repage \
        -filter Lanczos -resize "${width}x" -dither None -colors 256 \
        -depth 8 "ppm:$work/art_$lines.ppm"
done
{
    echo '/* Written by kernel/scripts/make_bootlogo_art.sh from the logo artwork.'
    echo ' * Do not edit: run the script again. */'
    echo '#include "core/bootlogo_art.h"'
    echo
    "$pack" bootlogo_art_1080 "$work/art_1080.ppm"
    echo
    "$pack" bootlogo_art_720 "$work/art_720.ppm"
} > src/core/bootlogo_art.c
echo "wrote src/core/bootlogo_art.c ($(wc -c < src/core/bootlogo_art.c) bytes)"
