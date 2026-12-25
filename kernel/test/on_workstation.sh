#!/usr/bin/env bash
# Runs one of this directory's QEMU tests on the workstation, which has QEMU
# and the cores for it, when this machine has neither (the laptop, away from
# the board's network).
#
#   on_workstation.sh <test script> <file argument>... [-- <plain argument>...]
#
# A file argument written +<file> is copied too but not passed to the script:
# one a plain argument names.
#
# The script and its files are copied into a fresh directory there, run, and
# removed. RIO_WORKSTATION names the machine (default: the VPN address of
# 192.168.86.119, whose pinned host key is what is checked).
set -euo pipefail

host="${RIO_WORKSTATION:-mmierzwinski@10.9.0.20}"
opts=(-o BatchMode=yes -o HostKeyAlias=192.168.86.119 -o StrictHostKeyChecking=yes)
script="$1"
shift
files=("$script")
args=()
while [ $# -gt 0 ] && [ "$1" != "--" ]; do
    file="$(readlink -f "${1#+}")"
    files+=("$file")
    [ "${1:0:1}" = + ] || args+=("$(basename "$file")")
    shift
done
[ $# -eq 0 ] || shift
dir="$(ssh "${opts[@]}" "$host" 'mktemp -d /tmp/rio-qemu.XXXXXX')"
trap 'ssh "${opts[@]}" "$host" "rm -rf -- $dir"' EXIT
scp -q "${opts[@]}" "${files[@]}" "$host:$dir/"
printf -v quoted '%q ' "${args[@]}" "$@"
# shellcheck disable=SC2029  # expanded here on purpose: quoted above
ssh "${opts[@]}" "$host" \
    "cd $dir && MINIKERN_EXTRA=$(printf %q "${MINIKERN_EXTRA:-}") HID_THROUGH_HUB=$(printf %q "${HID_THROUGH_HUB:-}") POWERCUT_KEEP=$(printf %q "${POWERCUT_KEEP:-}") TEST_TMPDIR=$dir bash ./$(basename "$script") $quoted"
