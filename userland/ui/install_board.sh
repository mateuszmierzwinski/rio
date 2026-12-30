#!/bin/bash
# install_board.sh — the desktop's programs built for the board and put on
# it, in one go (plan E5.4: "built with the system, installed with it").
#
#   bash userland/ui/install_board.sh              every program in the list below
#   bash userland/ui/install_board.sh calc paint   only those
#   RIO_SKIP_BUILD=1 bash ...                      install what each out/ already holds
#
# Each program is built by its own build_board.sh into its out/ directory.
# On the board the file that is replaced is kept beside it as
# <name>.prev-<time>, the new one is written under another name and moved
# into place (a running program keeps the file it has open), and the areas
# policy is loaded again at the end, since it names programs by their files
# AND by their contents: a program swapped without that is refused its areas
# (a new displayd served no windows until areactl ran, 2026-12-30). A program
# the policy names that is not on the board makes areactl refuse the whole
# area, so the policy in userland/rootfs/etc/rio/areas.d is installed by
# hand only once every program it names is there.
#
# The board is reached over ssh: RIO_BOARD (root@192.168.86.20 unless set),
# through RIO_BOARD_VIA when that is set (a machine on the wired network,
# as user@host: the laptop's Wi-Fi drops long copies). The board has no scp,
# so a file goes down an ssh pipe into `cat`.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
board=${RIO_BOARD:-root@192.168.86.20}
via=${RIO_BOARD_VIA:-}
stamp=$(date +%Y%m%d-%H%M%S)

# directory under userland/ui : the file in its out/ : where it goes on the board (/usr/bin unless said)
programs="
apps/calc:rio-calc
apps/disks:rio-disks
apps/edit:rio-edit
apps/files:rio-files
apps/games/crownhop:rio-crownhop
apps/games/fields:rio-fields
apps/games/flipside:rio-flipside
apps/games/kulki:rio-kulki
apps/games/riskybirds:rio-riskybirds
apps/mixer:rio-mixer
apps/music:rio-music
apps/paint:rio-paint
apps/pictures:rio-pictures
apps/recorder:rio-recorder
apps/settings:rio-settings
apps/tasks:rio-tasks
apps/terminal:rio-terminal
apps/vlc:rio-vlc
apps/webcam:rio-webcam
displayd:displayd:/sbin
"

# on_board <command>: run it on the board, through the wired machine when one is named.
on_board() {
    if [ -n "$via" ]; then
        ssh -o BatchMode=yes "$via" "ssh -o BatchMode=yes $board $(printf '%q' "$1")"
    else
        ssh -o BatchMode=yes "$board" "$1"
    fi
}

# put <local file> <path on the board>: the old file kept, the new one moved into place.
put() {
    name=$(basename "$2")
    if [ -n "$via" ]; then
        ssh -o BatchMode=yes "$via" "ssh -o BatchMode=yes $board 'cat > $2.new'" < "$1"
    else
        ssh -o BatchMode=yes "$board" "cat > $2.new" < "$1"
    fi
    on_board "chmod 755 $2.new; [ -f $2 ] && cp $2 $2.prev-$stamp; mv $2.new $2; echo installed $name"
}

# wanted <directory> [names...]: whether this program was asked for (all are, when none is named).
# A name is the directory's last part: "calc", "kulki", "displayd".
wanted() {
    [ "$#" -eq 1 ] && return 0
    want=${1##*/}
    shift
    for w in "$@"; do
        [ "$w" = "$want" ] && return 0
    done
    return 1
}

failed=""
for line in $programs; do
    dir=${line%%:*}
    rest=${line#*:}
    file=${rest%%:*}
    dest=/usr/bin
    [ "$rest" != "$file" ] && dest=${rest#*:}
    wanted "$dir" "$@" || continue
    if [ ! -f "$here/$dir/build_board.sh" ]; then
        echo "skipped $dir: no build_board.sh" >&2
        continue
    fi
    if [ -z "${RIO_SKIP_BUILD:-}" ] && ! sh "$here/$dir/build_board.sh" > /dev/null; then
        failed="$failed $dir"
        continue
    fi
    put "$here/$dir/out/$file" "$dest/$file" || failed="$failed $dir"
    [ "$file" = displayd ] && echo "displayd is on the board; it takes effect at: rc-service displayd restart (which closes every window)"
done
on_board "/sbin/areactl -dir /etc/rio/areas.d | tail -1"
if [ -n "$failed" ]; then
    echo "not installed:$failed" >&2
    exit 1
fi
