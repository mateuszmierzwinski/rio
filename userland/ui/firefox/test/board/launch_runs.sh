#!/bin/sh
# launch_runs.sh <label> <runs> [NAME=value...]: launch_timing.sh on the simple-page harness, <runs> times; LT_PROFILE=<dir> names
# the profile (one for each kind of run: a profile a killed Firefox left behind restores its session and never exits).
# prints launch-to-navigation, the ten loads and the whole run
label=$1; runs=$2; shift 2
profile=/tmp/ffprof-goal
for a in "$@"; do case "$a" in LT_PROFILE=*) profile=${a#LT_PROFILE=};; esac; done
i=0
while [ $i -lt $runs ]; do
  out=$(env "$@" $(dirname "$0")/launch_timing.sh $profile file:///tmp/simplepage/harness.html 1 2>&1)
  e0=$(echo "$out" | sed -n 's/.*epoch0_ns=\([0-9]*\).*/\1/p'); e1=$(echo "$out" | sed -n 's/.*epoch1_ns=\([0-9]*\).*/\1/p')
  o=$(echo "$out" | sed -n 's/^HARNESS origin_epoch_ms \([0-9]*\).*/\1/p' | head -1)
  loads=$(echo "$out" | sed -n 's/^HARNESS loads_ms //p' | head -1)
  s0=$(echo "$out" | sed -n 's/^stat0 cpu *//p'); s1=$(echo "$out" | sed -n 's/^stat1 cpu *//p')
  echo "$label run $i launch_to_nav_ms $(( ${o:-0} - e0/1000000 )) whole_ms $(( (e1-e0)/1000000 )) loads $loads | stat0 $s0 | stat1 $s1"
  i=$((i+1)); sleep 3
done
