#!/bin/sh
# launch_timing.sh <profile> <address> <gpu: 1|0>: Firefox through RIO's launcher on an address whose script
# closes the window when it is done (page/harness.html): the launch and the exit timed from outside, the
# page's own figures (HARNESS lines) from its standard output. Run on the board as root.
profile=$1; address=$2; gpu=$3
mkdir -p "$profile" /tmp/xdg
printf 'user_pref("toolkit.startup.max_resumed_crashes", -1);\nuser_pref("browser.shell.checkDefaultBrowser", false);\nuser_pref("dom.allow_scripts_to_close_windows", true);\nuser_pref("browser.dom.window.dump.enabled", true);\nuser_pref("devtools.console.stdout.content", true);\n' > "$profile/user.js"
c0=$(head -1 /proc/stat); t0=$(cut -d" " -f1 /proc/uptime); e0=$(date +%s%N)
env HOME=/root XDG_RUNTIME_DIR=/tmp/xdg RIO_FIREFOX_PROFILE=$profile RIO_FIREFOX_GPU=$gpu ${RIO_FIREFOX_LAUNCHER:-/opt/rio/firefox/rio-firefox} "$address" > /tmp/ffrio.log 2>&1 &
pid=$!
n=0; while [ $n -lt 300 ] && kill -0 $pid 2>/dev/null; do sleep 0.2; n=$((n+1)); done
t1=$(cut -d" " -f1 /proc/uptime); c1=$(head -1 /proc/stat); e1=$(date +%s%N)
kill -0 $pid 2>/dev/null && { echo "still running after 60 s: ended"; kill $pid; sleep 2; for q in $(ps | grep "[f]irefox" | sed "s/^ *//" | cut -d" " -f1); do kill $q; done; }
echo "gpu=$gpu start=$t0 end=$t1 epoch0_ns=$e0 epoch1_ns=$e1"; echo "stat0 $c0"; echo "stat1 $c1"
grep -a "^HARNESS" /tmp/ffrio.log | cut -c1-200 | sort -u
