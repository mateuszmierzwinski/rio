#!/bin/sh
# The plan's master copy is on the machine that serves the board (Matt,
# 2026-12-29: "move all cards there so we have centralized access"). This
# runs planview there, and carries the plan between there and this checkout.
#
#   plan_remote.sh run <planview arguments>   planview on the master copy (-update, -add, -move, -request, -reviews)
#   plan_remote.sh pull                       the master copy's plan files into this checkout, before a commit
#   plan_remote.sh docs                       after a push: the master's documents brought up to origin/main,
#                                             its plan files left as they are
#   plan_remote.sh seed                       once: this checkout's plan files become the master copy
#
# PLAN_HOST names the machine (default mmierzwinski@192.168.86.119).
set -eu
host=${PLAN_HOST:-mmierzwinski@192.168.86.119}
root=$(cd "$(dirname "$0")/../.." && pwd)
there='$HOME/rio-plan'
quoted() {
    for a in "$@"; do printf " '%s'" "$(printf '%s' "$a" | sed "s/'/'\\\\''/g")"; done
}
case ${1:-} in
run)
    shift
    # shellcheck disable=SC2029  # the arguments are quoted here, for the shell there
    ssh -o BatchMode=yes "$host" "cd $there && \$HOME/.local/bin/planview -csv docs/plan/devplan.csv$(quoted "$@")"
    ;;
pull)
    rsync -a --exclude '.devplan-*' --exclude '*.lock' "$host:rio-plan/docs/plan/" "$root/docs/plan/"
    ;;
seed)
    rsync -a --exclude '.devplan-*' --exclude '*.lock' "$root/docs/plan/" "$host:rio-plan/docs/plan/"
    ;;
docs)
    ssh -o BatchMode=yes "$host" "cd $there && git fetch --quiet origin && git restore --source=origin/main --worktree -- . ':(exclude)docs/plan'"
    ;;
*)
    sed -n '2,13p' "$0" >&2
    exit 2
    ;;
esac
