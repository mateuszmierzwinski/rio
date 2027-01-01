#!/bin/sh
# fffilm.sh <gpu 1|0> [seconds to let the browser settle before counting]: the film page in Firefox through RIO's launcher; the video unit's count before and after.
profile=/tmp/ffprof-film; gpu=$1
mkdir -p "$profile" /tmp/xdg
printf 'user_pref("toolkit.startup.max_resumed_crashes", -1);\nuser_pref("browser.shell.checkDefaultBrowser", false);\nuser_pref("dom.allow_scripts_to_close_windows", true);\nuser_pref("browser.dom.window.dump.enabled", true);\nuser_pref("media.autoplay.default", 0);\nuser_pref("media.autoplay.blocking_policy", 0);\n' > "$profile/user.js"
n0=$(grep node_frames_given /proc/vpu | cut -d" " -f2); c0=$(head -1 /proc/stat)
env HOME=/root XDG_RUNTIME_DIR=/tmp/xdg RIO_FIREFOX_PROFILE=$profile RIO_FIREFOX_GPU=$gpu /opt/rio/firefox/rio-firefox file:///tmp/simplepage/film.html?settle=${2:-0} > /tmp/fffilm.log 2>&1 &
pid=$!
n=0; while [ $n -lt 190 ] && kill -0 $pid 2>/dev/null; do sleep 1; n=$((n+1)); [ $n -eq 45 ] && grep state /proc/vpu | head -1; done
kill -0 $pid 2>/dev/null && { echo "still running after 190 s: ended"; kill $pid; sleep 2; for q in $(ps | grep "[f]irefox" | sed "s/^ *//" | cut -d" " -f1); do kill $q; done; }
n1=$(grep node_frames_given /proc/vpu | cut -d" " -f2); c1=$(head -1 /proc/stat)
echo "gpu=$gpu vpu_frames_given=$((n1-n0))"; echo "stat0 $c0"; echo "stat1 $c1"
grep -a "^FILM" /tmp/fffilm.log | cut -c1-4000
