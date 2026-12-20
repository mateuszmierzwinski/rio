#!/usr/bin/env bash
# gpu_soak.sh [minutes] — T5 and T7 over and over on the board (plan D4.1).
#
# Two loops run on the board at once, as T7 spends most of its time on the
# CPU: T7 without a pause, and T5 with a pause of 3 s after every 20, in which
# the GPU may go to sleep. They run under nohup, so a lost VPN does not end them.
# Every run's checksum is compared with Linux's.
#
# A hang is a loop that says nothing for two minutes, or a board that does not
# answer while the bridge's network does. Then the kernel debugger writes its
# dump to .cache/kdl/, the board is power-cycled (gen_goregress.sh) and the
# soak has failed. A GPU reset, a wrong picture or a failed run fails it too.
# The whole record is in .cache/soak/.
#
# The board must be booted with minikern.pvr. RIO_BOARD, RIO_UART and
# RIO_WORKSTATION are as in the other tools here.
set -uo pipefail

cd "$(dirname "$0")/../.."
. tools/hil/wrap.sh
minutes="${1:-60}"
[[ "$minutes" =~ ^[1-9][0-9]*$ ]] || { echo "usage: $0 [minutes]" >&2; exit 2; }
board="${RIO_BOARD:-192.168.86.20}"
uart="${RIO_UART:-192.168.86.29:2323}"
workstation="${RIO_WORKSTATION:-mmierzwinski@10.9.0.20}"
want_t5=8071cffc0b3face9
want_t7=32ff0065ebf2dbd6
quiet_limit=120 # s; T7 takes 40
out="$PWD/.cache/soak/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$out"

on_board() { ${RIO_HIL_WRAP:-} ssh -o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=10 "root@$board" "$@"; }
say() { echo "$(date -u +%H:%M:%S) gpu_soak: $*" | tee -a "$out/soak.log"; }

# network_up: without the VPN, the board's silence says nothing about the board.
network_up() {
    [ -z "${RIO_HIL_WRAP:-}" ] || ssh -o BatchMode=yes -o ConnectTimeout=15 -o HostKeyAlias=192.168.86.119 "$workstation" true 2> /dev/null
}

start_loops() {
    # shellcheck disable=SC2016  # expanded on the board
    on_board 'cat > /tmp/soak.sh' << 'BOARD'
export PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1
end=$(( $(date +%s) + $2 * 60 ))
n=0
echo "$(date +%s) start"
while [ "$(date +%s)" -lt "$end" ]; do
	line=$(/usr/lib/rio/gpu/$1 2>/dev/null)
	echo "$(date +%s) rc=$? $line"
	n=$((n + 1))
	if [ "$1" = t5_triangle ] && [ $((n % 20)) -eq 0 ]; then sleep 3; fi
done
echo "$(date +%s) end"
BOARD
    on_board "head -1 /dev/rio-gpu; grep -E 'MemFree|Areas' /proc/meminfo; for t in t5_triangle t7_blur; do
        nohup sh /tmp/soak.sh \$t $minutes > /tmp/soak-\$t.log 2>&1 < /dev/null & done"
}

# poll prints, for both loops: seconds since the last line, lines, "end" or not.
poll() {
    # shellcheck disable=SC2016
    on_board 'now=$(date +%s); for t in t5_triangle t7_blur; do l=$(tail -n 1 /tmp/soak-$t.log); a=${l%% *}
        [ -n "$a" ] || a=0; e=running; case "$l" in *" end") e=end;; esac; echo "$t $((now - a)) $(wc -l < /tmp/soak-$t.log) $e"; done'
}

hung() {
    say "HANG: $1"
    local kdl
    bazel build //tools/kdl/cmd/kdl > /dev/null 2>&1
    kdl="$PWD/$(bazel cquery --output=files //tools/kdl/cmd/kdl 2> /dev/null | head -1)"
    mkdir -p .cache/kdl
    on_board 'cat /dev/rio-gpu; cat /tmp/soak-*.log' > "$out/board-at-hang.txt" 2>&1
    ${RIO_HIL_WRAP:-} "$kdl" -uart "$uart" -dump -o "$out/kdl.txt" || say "no whole dump"
    say "power-cycling"
    ./gen_goregress.sh > "$out/goregress.log" 2>&1
    say "after the power cycle: $(grep goregress: "$out/goregress.log" | tail -1)"
    say "FAILED, see $out"
    exit 1
}

# watch returns when both loops have ended by themselves.
watch() {
    local silent=0 answer
    while sleep 30; do
        if ! answer="$(poll 2> /dev/null)" || [ -z "$answer" ]; then
            network_up || { say "no network to the workstation; waiting"; continue; }
            silent=$((silent + 1))
            [ "$silent" -lt 4 ] || hung "the board does not answer"
            continue
        fi
        silent=0
        echo "$(date -u +%H:%M:%S) $(tr '\n' ' ' <<< "$answer")" >> "$out/soak.log"
        [ "$(grep -c ' end$' <<< "$answer")" -lt 2 ] || return 0
        awk -v limit="$quiet_limit" '$4 != "end" && $2 > limit {exit 1}' <<< "$answer" || hung "a loop stands still: $answer"
    done
}

# judge counts the runs of one loop and those that were not right.
judge() {
    local log="$out/$1.log" runs bad
    on_board "cat /tmp/soak-$1.log" > "$log"
    runs="$(grep -c ' rc=' "$log")"
    bad="$(grep ' rc=' "$log" | grep -cv " rc=0 .*\"pass\":true.*\"checksum\":\"$2\"")"
    say "$1: $runs runs, $bad not right"
    [ "$runs" -gt 0 ] && [ "$bad" -eq 0 ] && grep -q ' end$' "$log"
}

before="$(start_loops)" || { say "the loops do not start"; exit 1; }
grep -q 'up=' <<< "$before" || { say "no GPU: boot with minikern.pvr"; exit 1; }
say "$minutes minutes; before: $(tr '\n' ' ' <<< "$before")"
watch
failed=0
judge t5_triangle "$want_t5" || failed=1
judge t7_blur "$want_t7" || failed=1
after="$(on_board "sleep 5; head -1 /dev/rio-gpu; grep -E 'MemFree|Areas' /proc/meminfo; rm -f /tmp/soak*")"
say "after: $(tr '\n' ' ' <<< "$after")"
resets() { sed -n 's/.* resets=\([0-9]*\).*/\1/p' <<< "$1"; }
[ "$(resets "$before")" = "$(resets "$after")" ] || { say "the GPU was reset"; failed=1; }
[ "$failed" -eq 0 ] || { say "FAILED, see $out"; exit 1; }
say "PASS, see $out"
