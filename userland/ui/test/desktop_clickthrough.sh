#!/bin/bash
# desktop_clickthrough.sh — the desktop's functional test on the board: what a
# person does with the mouse and the keys, done through vncd, each step judged
# by what the board then shows (processes, files), not by pictures.
#
#   userland/ui/test/desktop_clickthrough.sh [board]      (default root@192.168.86.20)
#
# It drives the one desktop the board has: never run it while somebody is using
# the board. It restarts the desktop first (every open window closes): a new
# window's place depends on how many were opened before it, and the clicks
# below are for the first three. It starts vncd with a password of its own for
# the run and stops it after, closes the programs it opened, and leaves the
# settings as they were.
# The places it clicks are the desktop's at 1280x720 (docs: `launch.c` for the
# Menu's rows and the icons, `desktop.c` for the panel).
# Exit status: 0 when every step passed.
set -u
board=${1:-root@192.168.86.20}
root=$(cd "$(dirname "$0")/../../.." && pwd)
work=$(mktemp -d)
ssh_board() { ssh -o BatchMode=yes -o ConnectTimeout=8 "$board" "$@"; }
probe=$(cd "$root" && bazel build //userland/quokkaos/cmd/vncprobe >/dev/null 2>&1 &&
    bazel cquery --output=files //userland/quokkaos/cmd/vncprobe 2>/dev/null | head -1)
[ -x "$root/$probe" ] || { echo "desktop_clickthrough: vncprobe did not build" >&2; exit 2; }
failed=0

cleanup() {
    ssh_board 'p=$(ps | grep "[v]ncd" | sed "s/^ *//" | cut -d" " -f1 | head -1); [ -n "$p" ] && kill $p
        rm -f /tmp/vncd.pass /tmp/clickthrough-typed
        for p in $(ps | grep "[r]io-" | sed "s/^ *//" | cut -d" " -f1); do kill $p; done' >/dev/null 2>&1
    rm -rf "$work"
}
trap cleanup EXIT

# One act on the desktop: vncprobe's arguments (a click, a key, a drag...).
act() {
    "$root/$probe" -addr "${board#*@}:5900" -passfile "$work/pass" "$@" >/dev/null 2>&1
    sleep 1
}
# How many processes match a pattern on the board.
running() { ssh_board "ps | grep -c '$1'" 2>/dev/null; }
# A step's verdict: its name, and the test to make.
check() {
    local name=$1
    shift
    if "$@"; then
        echo "PASS  $name"
    else
        echo "FAIL  $name"
        failed=$((failed + 1))
    fi
}
is() { [ "$1" = "$2" ]; }

pw=$(head -c 12 /dev/urandom | base64 | tr -dc A-Za-z0-9 | head -c 8)
(umask 077; printf '%s\n' "$pw" > "$work/pass")
ssh_board "for p in \$(ps | grep '[r]io-' | sed 's/^ *//' | cut -d' ' -f1); do kill \$p; done
    rc-service displayd restart >/dev/null 2>&1; sleep 3
    umask 077; printf '%s\n' $pw > /tmp/vncd.pass
    (/sbin/vncd -input -passfile /tmp/vncd.pass -addr :5900 > /tmp/vncd.log 2>&1 < /dev/null &); sleep 2" || exit 2
desktop=$(ssh_board 'ps | grep "[d]isplayd" | sed "s/^ *//" | cut -d" " -f1 | head -1')
check "the desktop is running" [ -n "$desktop" ]
clock=$(ssh_board 'grep "^clock=" /etc/rio/desktop.conf 2>/dev/null')

act -click 40,15                      # the Menu's tab
act -click 60,61                      # Terminal
check "Menu starts the Terminal" is "$(running '[r]io-terminal')" 1
act -type 'touch /tmp/clickthrough-typed'
act -key Return
check "a new window takes the keys without a click" ssh_board 'test -f /tmp/clickthrough-typed'
act -key Super+Up
act -key Super+Down
check "the Terminal lives through maximize and restore" is "$(running '[r]io-terminal')" 1
act -key Alt+F4
sleep 1
check "Alt+F4 closes the Terminal" is "$(running '[r]io-terminal')" 0

act -click 70,345 -double             # the Home icon
check "a double click on a desktop icon starts Files" is "$(running '[r]io-files')" 1
act -wheel 532,332,3
act -click 277,156                    # Up (the second window: 32 further right and down)
check "Files lives through the wheel and Up" is "$(running '[r]io-files')" 1
act -click 1247,182                   # its taskbar plate's close mark
sleep 1
check "the plate's close mark closes Files" is "$(running '[r]io-files')" 0

act -click 40,15
act -click 60,156                     # System Settings
check "Menu starts System Settings" is "$(running '[r]io-settings')" 1
act -click 1055,284                    # the 12-hour clock's toggle, in its Desktop view (the third window)
other=$(ssh_board 'grep "^clock=" /etc/rio/desktop.conf 2>/dev/null')
check "the clock toggle writes the setting" [ -n "$other" -a "$other" != "$clock" ]
act -click 1055,284
back=$(ssh_board 'grep "^clock=" /etc/rio/desktop.conf 2>/dev/null')
check "and puts it back" is "$back" "${clock:-clock=24}"
act -key Alt+F4
sleep 1
check "Alt+F4 closes System Settings" is "$(running '[r]io-settings')" 0

now=$(ssh_board 'ps | grep "[d]isplayd" | sed "s/^ *//" | cut -d" " -f1 | head -1')
check "the desktop never restarted" is "$now" "$desktop"
echo "desktop_clickthrough: $failed failed"
exit $((failed != 0))
