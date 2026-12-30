#!/bin/sh
# planview installed for the user who runs this, with no root (the interim way:
# CLAUDE.md Rule 26's nginx bundle is install.sh). Run it on the machine that
# serves the board, from a directory holding this bundle and the binary:
#
#   ./install-user.sh <path to the planview binary> <git URL of the repository>
#
# It is safe to run again: the binary and the unit are replaced, the token and
# the plan's copy are kept.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
binary=${1:?the planview binary}
repository=${2:?the git URL of the repository}
mkdir -p "$HOME/.local/bin" "$HOME/.config/planview" "$HOME/.config/systemd/user"
install -m 0755 "$binary" "$HOME/.local/bin/planview.new"
mv "$HOME/.local/bin/planview.new" "$HOME/.local/bin/planview"
command -v restorecon > /dev/null 2>&1 && restorecon "$HOME/.local/bin/planview" || true
if [ ! -d "$HOME/rio-plan/.git" ]; then
    git clone --quiet "$repository" "$HOME/rio-plan"
fi
env_file=$HOME/.config/planview/planview.env
if [ ! -f "$env_file" ]; then
    token=$(head -c 24 /dev/urandom | base64 | tr -dc A-Za-z0-9 | head -c 28)
    sed "s/^PLANVIEW_TOKEN=.*/PLANVIEW_TOKEN=$token/" "$here/planview.env.example" > "$env_file"
    chmod 0600 "$env_file"
    echo "a new token was made: it is in $env_file"
fi
install -m 0644 "$here/planview-user.service" "$HOME/.config/systemd/user/planview.service"
systemctl --user daemon-reload
systemctl --user enable --quiet planview
systemctl --user restart planview
loginctl enable-linger "$USER" 2> /dev/null || echo "note: lingering could not be switched on: the board runs while $USER is logged in"
sleep 2
port=$(sed -n 's/^PLANVIEW_LISTEN=.*:\([0-9]*\)$/\1/p' "$env_file")
if [ "$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${port:-8088}/healthz")" = 200 ]; then
    echo "planview is serving on port ${port:-8088}"
else
    echo "planview did not answer: journalctl --user -u planview" >&2
    exit 1
fi
