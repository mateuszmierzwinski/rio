# Runs after prelude.sh. The paths arrive in variables, never pasted into
# this text. rc.conf is plain; conf.d is read under set -a, so every
# variable it assigns is exported and reaches the started command by name.
if [ -r "$RC_CONF" ]; then
	. "$RC_CONF"
fi
set -a
if [ -r "$RC_CONFD_BASE" ]; then
	. "$RC_CONFD_BASE"
fi
if [ "$RC_CONFD" != "$RC_CONFD_BASE" ] && [ -r "$RC_CONFD" ]; then
	. "$RC_CONFD"
fi
set +a
. "$RC_SERVICE"
_rc_dispatch "$@"
