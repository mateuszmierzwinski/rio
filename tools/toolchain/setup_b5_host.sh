#!/bin/sh
# setup_b5_host.sh — the host tools the musl userland cross-builds need (plan B5).
#
#   tools/toolchain/setup_b5_host.sh       # idempotent
#
# meson (libdrm, Mesa, the media stack) and the Python build dependencies of
# Mesa (mako, PyYAML) and libplacebo (jinja2, its shader templates), in a private venv
# at ~/.cache/rio-b5-tools: no root, nothing installed system-wide, nothing in
# the repository. Third-party build tools only (root CLAUDE.md, "Tech stack"):
# no RIO project builds, tests or generates code with them. Versions are
# exact, so two machines resolve the same tools.
set -eu

venv=${RIO_B5_TOOLS:-$HOME/.cache/rio-b5-tools}

log() { echo "setup_b5_host: $*"; }

[ -x "$venv/bin/python" ] || python3 -m venv "$venv"
"$venv/bin/python" -m pip install -q --disable-pip-version-check \
	meson==1.12.1 mako==1.4.3 PyYAML==6.0.5 packaging==26.4 jinja2==3.1.6
log "meson $("$venv/bin/meson" --version) in $venv"
