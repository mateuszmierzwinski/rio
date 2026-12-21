#!/bin/sh
# compare.sh <reference> <minikern>: kms_test's two outputs, as plan E2.7 judges them.
# Every SAME line must be identical, in order. Of the PROP lines, the properties
# every atomic KMS driver has (made by the DRM core, not the driver) must be
# identical too; a driver's own (vkms: gamma, background colour, rotation, YUV
# colour) and INFO lines are left out. Exit 0 when they agree.
set -eu
core='ACTIVE|MODE_ID|OUT_FENCE_PTR|VRR_ENABLED|DPMS|link-status|non-desktop|TILE|CRTC_ID|type|FB_ID|IN_FENCE_FD|CRTC_[XYWH]|SRC_[XYWH]|IN_FORMATS'
pick() { grep -E "^SAME |^PROP [a-z0-9()]+ ($core): " "$1" | sed 's/^PROP \([a-z0-9()]*\) \([A-Za-z_-]*\): \(.*\) | value .*/PROP \1 \2: \3/'; }
a=$(mktemp) b=$(mktemp)
trap 'rm -f "$a" "$b"' EXIT
pick "$1" > "$a"
pick "$2" > "$b"
if diff -u "$a" "$b"; then
	echo "compare: $(wc -l < "$a") lines agree"
else
	echo "compare: they differ"
	exit 1
fi
