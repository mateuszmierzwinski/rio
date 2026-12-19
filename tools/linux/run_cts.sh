#!/bin/bash
# run_cts.sh <directory of deqp-vk> <result list> <pattern>...: runs the
# cases that match and writes "<status> <case>" lines, sorted (plan A9.2).
#
# Runs on the board. deqp-vk runs all cases in one process, so one that kills
# it, or hangs for five minutes, would take the rest with it: that case is
# written down as Crash, and the run goes on after it.
set -uo pipefail

cd "$1" || exit 1
out="$2"
shift 2
export PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

for pattern in "$@"; do
    rm -f dEQP-VK-cases.txt
    ./deqp-vk --deqp-case="dEQP-VK.$pattern" --deqp-runmode=txt-caselist --deqp-log-filename=/dev/null > /dev/null 2>&1
    sed -n 's/^TEST: //p' dEQP-VK-cases.txt
done | sort -u > "$work/all"
: > "$work/done"
echo "run_cts: $(wc -l < "$work/all") cases"

# finished: "<status> <case>" for each whole result in a run's output.
finished() {
    awk -F"'" '/^Test case /{name=$2; next}
        name != "" && /^  [A-Z]/{status=substr($0, 3); at=index(status, " ("); if (at) status=substr(status, 1, at - 1)
            gsub(/ /, "", status); print status, name; name=""}' "$1"
}

while cut -d' ' -f2 "$work/done" | sort | comm -13 - "$work/all" > "$work/left" && [ -s "$work/left" ]; do
    ./deqp-vk --deqp-caselist-file="$work/left" --deqp-log-filename=/dev/null --deqp-log-images=disable \
        --deqp-log-shader-sources=disable > "$work/log" 2>&1 &
    run=$!
    size=-1
    while kill -0 "$run" 2> /dev/null; do
        for _ in $(seq 300); do kill -0 "$run" 2> /dev/null || break; sleep 1; done
        now="$(stat -c %s "$work/log")"
        [ "$now" -ne "$size" ] || kill -9 "$run" 2> /dev/null
        size="$now"
    done
    wait "$run"
    rc=$?
    before="$(wc -l < "$work/done")"
    finished "$work/log" >> "$work/done"
    cp "$work/done" "$out" # what there is, should this script be stopped
    if grep -q '^DONE!' "$work/log"; then
        [ "$(wc -l < "$work/done")" -gt "$before" ] && continue
        echo "run_cts: deqp-vk finished and no result could be read"; exit 1
    fi
    victim="$(sed -n "s/^Test case '\(.*\)'\.\.$/\1/p" "$work/log" | tail -1)"
    [ -n "$victim" ] || { echo "run_cts: deqp-vk fails before its first case (exit $rc)"; tail -5 "$work/log"; exit 1; }
    grep -q " $victim\$" "$work/done" || echo "Crash $victim" >> "$work/done"
    echo "run_cts: exit $rc at $victim"
    [ "$(wc -l < "$work/done")" -gt "$before" ] || { echo "run_cts: no progress"; exit 1; }
done
sort -k2 "$work/done" > "$out"
cut -d' ' -f1 "$out" | sort | uniq -c
