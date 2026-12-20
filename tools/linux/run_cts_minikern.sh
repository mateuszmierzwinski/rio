#!/usr/bin/env bash
# run_cts_minikern.sh [-k <pattern>] <directory of deqp-vk> — Khronos' tests on minikern, the
# cases that ran on the Linux oracle (plan D5.2, refs/linux-oracle/deqp).
#
# run_cts.sh does this on the oracle, but the board's own shell has neither
# bash nor awk: here the laptop reads the results, and the board only runs
# deqp-vk, under nohup so that a lost VPN does not end it. A case that kills
# deqp-vk, or after which nothing is said for five minutes, is written down
# as Crash and the run goes on after it.
#
# Writes .cache/cts/<time>/results.txt ("<status> <case>") and what differs
# from the oracle's list. With -k <pattern>, only the cases that match.
# Exits 0 when no case does worse than there. The board must be booted with minikern.pvr; deqp-vk is put into /root/cts and left there.
set -uo pipefail

usage="usage: $0 [-k <pattern>] <directory of deqp-vk>"
pattern=.
if [ "${1:-}" = -k ]; then pattern="${2:?$usage}"; shift 2; fi
cts="$(cd "${1:?$usage}" && pwd)" || exit 2
cd "$(dirname "$0")/../.."
. tools/hil/wrap.sh
board="${RIO_BOARD:-192.168.86.20}"
out="$PWD/.cache/cts/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$out"
runs=0
eval "$(sed -n '/^finished() {/,/^}/p' tools/linux/run_cts.sh)" # how a result is read, in one place

on_board() { ${RIO_HIL_WRAP:-} ssh -o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=10 "root@$board" "$@"; }
say() { echo "$(date -u +%H:%M:%S) run_cts_minikern: $*" | tee -a "$out/run.log"; }

# install copies the program and the only data files that these cases read; all
# 1800 of them take a quarter of an hour over a VPN, one by one.
install() {
    local data=vulkan/amber/compute
    [ "$(on_board "cat /root/cts/installed 2>/dev/null")" = "$(sha256sum "$cts/deqp-vk" | cut -d' ' -f1)" ] && return 0
    say "copying deqp-vk to the board"
    on_board "mkdir -p /root/cts/$data" &&
        ${RIO_HIL_WRAP:-} scp -C -q "$cts/deqp-vk" "root@$board:/root/cts/" &&
        ${RIO_HIL_WRAP:-} scp -C -q -r "$cts/$data"/. "root@$board:/root/cts/$data/" &&
        sha256sum "$cts/deqp-vk" | cut -d' ' -f1 | on_board 'cat > /root/cts/installed'
}

# left: the cases without a result yet.
left() { cut -d' ' -f2 "$out/done" | sort | comm -13 - "$out/all"; }

start() {
    # No `( … & )` here: the board's older shells lose such a job.
    on_board 'cat > /root/cts/cases.txt' < "$out/left" &&
        on_board 'cd /root/cts; rm -f rc; export PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1
            nohup sh -c "./deqp-vk --deqp-caselist-file=cases.txt --deqp-log-filename=/dev/null --deqp-log-images=disable --deqp-log-shader-sources=disable; echo \$? > rc" > run.txt 2>&1 < /dev/null &
            sleep 1'
}

# wait_for_end prints how it ended: an exit status, or "stuck".
wait_for_end() {
    local size=-1 same=0 answer
    while sleep 20; do
        answer="$(on_board 'cat /root/cts/rc 2>/dev/null || echo running; wc -c < /root/cts/run.txt' 2> /dev/null | tr '\n' ' ')"
        case "$answer" in
        "") same=$((same + 1)) ;; # no network, or no board
        running*)
            if [ "${answer#running }" = "$size" ]; then same=$((same + 1)); else same=0; fi
            size="${answer#running }" ;;
        *) echo "${answer%% *}"; return ;;
        esac
        [ "$same" -lt 15 ] || { on_board 'pkill deqp-vk || killall deqp-vk' > /dev/null 2>&1; echo stuck; return; }
    done
}

xzcat refs/linux-oracle/deqp/results.txt.xz | cut -d' ' -f2 | grep -E -- "$pattern" | sort -u > "$out/all"
: > "$out/done"
install || { say "cannot copy"; exit 1; }
say "$(wc -l < "$out/all") cases; $(on_board 'head -1 /dev/rio-gpu')"
while left > "$out/left" && [ -s "$out/left" ]; do
    start || { say "cannot start"; exit 1; }
    end="$(wait_for_end)"
    on_board 'cat /root/cts/run.txt' > "$out/log" || { say "the board does not answer ($end)"; exit 1; }
    before="$(wc -l < "$out/done")"
    finished "$out/log" >> "$out/done"
    runs=$((runs + 1))
    xz -c "$out/log" > "$out/log-$runs.xz" # deqp-vk also ends, in order, after a ResourceError
    if ! grep -q '^DONE!' "$out/log"; then
        victim="$(sed -n "s/^Test case '\(.*\)'\.\.$/\1/p" "$out/log" | tail -1)"
        [ -n "$victim" ] || { say "fails before its first case ($end)"; tail -5 "$out/log"; exit 1; }
        grep -q " $victim\$" "$out/done" || echo "Crash $victim" >> "$out/done"
        say "ended ($end) at $victim"
    fi
    [ "$(wc -l < "$out/done")" -gt "$before" ] || { say "no progress ($end)"; exit 1; }
done
sort -k2 "$out/done" > "$out/results.txt"
say "$(cut -d' ' -f1 "$out/results.txt" | sort | uniq -c | tr '\n' ' '); $(on_board 'head -1 /dev/rio-gpu')"
diff <(xzcat refs/linux-oracle/deqp/results.txt.xz | sort -k2) "$out/results.txt" > "$out/differences.txt"
worse="$(join -1 2 -2 2 <(xzcat refs/linux-oracle/deqp/results.txt.xz | sort -k2) "$out/results.txt" |
    awk '$2 != $3 && $3 != "Pass"' | tee "$out/worse.txt" | wc -l)"
say "$(grep -c '^>' "$out/differences.txt") differ from Linux, $worse of them for the worse; $out"
[ "$worse" -eq 0 ]
