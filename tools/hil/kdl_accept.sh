#!/usr/bin/env bash
# kdl_accept.sh — the kernel debugger on the board, through the real UART
# (plan K3.12, and what GATE-K asks for): 20 times the same eight commands,
# every one answered whole, and the machine runs on afterwards.
#
# Exits 0 when all 160 answers came and the board's sshd answers at the end.
# The board's programs stand still for the seconds this takes. From another
# network it goes over the VPN by itself (wrap.sh); RIO_BOARD and RIO_UART name
# the board and the bridge's UART port.
set -uo pipefail

cd "$(dirname "$0")/../.."
. tools/hil/wrap.sh
board="${RIO_BOARD:-192.168.86.20}"
uart="${RIO_UART:-192.168.86.29:2323}"
rounds=20
commands="help; threads; procs; irqs; areas; bt; mem 0x40200000 1024; dmesg 5"

bazel build //tools/kdl/cmd/kdl > /dev/null 2>&1 || { echo "kdl_accept: kdl does not build"; exit 1; }
kdl="$PWD/$(bazel cquery --output=files //tools/kdl/cmd/kdl 2> /dev/null | head -1)"
mkdir -p .cache/kdl
out="$PWD/.cache/kdl/accept-$(date -u +%Y%m%dT%H%M%SZ).txt"

${RIO_HIL_WRAP:-} "$kdl" -uart "$uart" -run "$commands" -repeat "$rounds" -cont > "$out" 2>&1
rc=$?
failed=0
# kdl itself compares the rounds, and exits 0 only when each command was
# answered whole, with rc 0 and the same every time; it prints one of them.
while read -r name; do
    grep -qxF "kdl> $name" "$out" || { echo "kdl_accept: no answer to \"$name\""; failed=1; }
done < <(tr ';' '\n' <<< "$commands" | sed 's/^ //')
${RIO_HIL_WRAP:-} ssh -o BatchMode=yes -o ConnectTimeout=15 "root@$board" true || { echo "kdl_accept: the board does not answer afterwards"; failed=1; }
[ "$rc" -eq 0 ] && [ "$failed" -eq 0 ] || { echo "kdl_accept: FAILED (kdl exit $rc), see $out"; exit 1; }
echo "kdl_accept: PASS, $((rounds * 8)) commands, $(wc -l < "$out") lines, $out"
