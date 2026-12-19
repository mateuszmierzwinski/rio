#!/usr/bin/env bash
# Every imported file offers MIT and names its owner.
set -euo pipefail
cd third_party/c/powervr/imagination
n=0
for f in *; do
    head -1 "$f" | grep -qF 'SPDX-License-Identifier: GPL-2.0-only OR MIT' || { echo "$f does not offer MIT"; exit 1; }
    head -5 "$f" | grep -q 'Copyright (c)' || { echo "$f names no owner"; exit 1; }
    n=$((n + 1))
done
[ "$n" -gt 10 ] && echo "$n files offer MIT"
