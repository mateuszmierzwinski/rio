#!/usr/bin/env bash
# hang_dump.sh — what a hung board can still say, before its power is cut
# (plan K3.10).
#
# A board whose sshd sends no banner is taken for hung: kdl stops it through
# the UART and writes the standard dump to .cache/kdl/<UTC timestamp>.txt. A
# board that answers is left alone. **Afterwards the machine stays stopped**,
# so this belongs right before a power cycle, where gen_goregress.sh calls it.
#
# Always exits 0: no dump is not a reason to keep a dead board. With
# RIO_HIL_WRAP (tools/hil/wrap.sh sets it) it goes over the VPN as the gate does. RIO_BOARD and RIO_UART
# name the board and the bridge's UART port.
set -uo pipefail

cd "$(dirname "$0")/../.."
. tools/hil/wrap.sh
board="${RIO_BOARD:-192.168.86.20}"
uart="${RIO_UART:-192.168.86.29:2323}"

# The banner, not the connection: the VPN's wrapper accepts any connection.
answers() {
    # shellcheck disable=SC2016  # expanded by the inner shell
    ${RIO_HIL_WRAP:-} timeout 15 bash -c \
        'exec 3<> "/dev/tcp/$1/22" && read -r -t 10 line <&3 && [[ "$line" == SSH-* ]]' _ "$board" 2> /dev/null
}

if answers || answers; then
    exit 0
fi
echo "hang_dump: $board does not answer; asking its kernel debugger"
bazel build //tools/kdl/cmd/kdl > /dev/null 2>&1 || { echo "hang_dump: kdl does not build"; exit 0; }
kdl="$PWD/$(bazel cquery --output=files //tools/kdl/cmd/kdl 2> /dev/null | head -1)"
mkdir -p .cache/kdl
out="$PWD/.cache/kdl/$(date -u +%Y%m%dT%H%M%SZ).txt"
if ${RIO_HIL_WRAP:-} "$kdl" -uart "$uart" -dump -o "$out"; then
    echo "hang_dump: $out ($(wc -l < "$out") lines)"
else
    echo "hang_dump: no whole dump (the board is off, or its kernel has no debugger); see $out"
fi
exit 0
