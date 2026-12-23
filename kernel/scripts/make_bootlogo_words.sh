#!/bin/bash
# Writes kernel/src/core/bootlogo_words.c: the boot screen's status lines
# ("Starting up", "Restarting", "Shutting down") set in Inter Medium, for 1080
# and for 720 lines. The kernel has no font: the words are pictures, packed as
# the logo is (Matt, 2026-12-23: a classic sans, not dots).
#
#   kernel/scripts/make_bootlogo_words.sh
#
# Needs ImageMagick (`magick`). Run it again when a word or the face changes,
# and commit what it writes: the build never runs it. Inter is under the SIL
# Open Font License (third_party/fonts/inter), which allows its letters to be
# embedded as pictures.
set -euo pipefail
cd "$(dirname "$0")/.."
font="../third_party/fonts/inter/Inter-Medium.ttf"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
bazel build //kernel:bootlogo_pack >/dev/null
pack="$(bazel cquery --output=files //kernel:bootlogo_pack 2>/dev/null | head -1)"
pack="$(cd .. && pwd)/$pack"

# The navy of the logo's "OS" on white: the screen multiplies it onto its ground.
words=("starting:Starting up" "restarting:Restarting" "shutting_down:Shutting down")
{
    echo '/* Written by kernel/scripts/make_bootlogo_words.sh from Inter Medium.'
    echo ' * Do not edit: run the script again. */'
    echo '#include "core/bootlogo_art.h"'
    for spec in 1080:18 720:12; do
        lines="${spec%%:*}" size="${spec##*:}"
        for word in "${words[@]}"; do
            name="${word%%:*}" text="${word#*:}"
            magick -background white -fill '#101e3e' -font "$font" -pointsize "$size" "label:$text" \
                -trim +repage -dither None -colors 64 -depth 8 "ppm:$work/$name.ppm"
            echo
            "$pack" "bootlogo_word_${name}_$lines" "$work/$name.ppm"
        done
    done
} > src/core/bootlogo_words.c
echo "wrote src/core/bootlogo_words.c ($(wc -c < src/core/bootlogo_words.c) bytes)"
