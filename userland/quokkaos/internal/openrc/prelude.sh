# openrc-run's library, run before rc.conf, conf.d and the service script.
# It defines the default start, stop and status — a script that defines its
# own replaces them — and the dispatcher. The helpers (ebegin, checkpath,
# service_set_value …) are built into openrc-run; _rc_daemon builds the
# start-stop-daemon or supervise-daemon command line from the variables.

start() {
	_rc_default start "Starting"
}

stop() {
	_rc_default stop "Stopping"
}

status() {
	_rc_daemon status
}

# _rc_default runs the default start or stop through the supervisor.
_rc_default() {
	if [ -z "${command-}" ]; then
		[ "$1" = stop ] && return 0
		eerror "${RC_SVCNAME}: neither start() nor command is defined"
		return 1
	fi
	ebegin "$2 ${name:-$RC_SVCNAME}"
	_rc_daemon "$1"
	eend $? "${RC_SVCNAME}: $1 failed"
}

# _rc_hook runs a hook (start_pre …) when the script defines it.
_rc_hook() {
	if _rc_defined "$1"; then
		"$1"
	fi
}

# _rc_start is `start`: the checks, the hooks and the state around start().
_rc_start() {
	if service_started; then
		ewarn "WARNING: ${RC_SVCNAME} has already been started"
		return 0
	fi
	_rc_required || return 1
	mark_service_starting
	if _rc_hook start_pre && start && _rc_hook start_post; then
		mark_service_started
		return 0
	fi
	mark_service_failed
	return 1
}

# _rc_stop is `stop`, the mirror of _rc_start.
_rc_stop() {
	if service_stopped; then
		ewarn "WARNING: ${RC_SVCNAME} is already stopped"
		return 0
	fi
	mark_service_stopping
	if _rc_hook stop_pre && stop && _rc_hook stop_post; then
		mark_service_stopped
		return 0
	fi
	mark_service_failed
	return 1
}

# _rc_extra runs an extra command the script declares, if it declares it.
_rc_extra() {
	for _rc_c in ${extra_commands-} ${extra_started_commands-} ${extra_stopped_commands-}; do
		if [ "$_rc_c" = "$1" ] && _rc_defined "$1"; then
			_rc_extra_allowed "$1" || return 1
			"$1"
			return
		fi
	done
	_rc_usage
	return 1
}

# _rc_extra_allowed refuses a started-only command on a stopped service
# and a stopped-only command on a started one.
_rc_extra_allowed() {
	for _rc_c in ${extra_started_commands-}; do
		if [ "$_rc_c" = "$1" ] && ! service_started; then
			eerror "${RC_SVCNAME}: cannot $1 as it has not been started"
			return 1
		fi
	done
	for _rc_c in ${extra_stopped_commands-}; do
		if [ "$_rc_c" = "$1" ] && service_started; then
			eerror "${RC_SVCNAME}: cannot $1 as it has been started"
			return 1
		fi
	done
	return 0
}

# _rc_usage says which commands the script takes.
_rc_usage() {
	_rc_cmds="start|stop|restart|status|describe"
	for _rc_c in ${extra_commands-} ${extra_started_commands-} ${extra_stopped_commands-}; do
		_rc_cmds="$_rc_cmds|$_rc_c"
	done
	eerror "Usage: ${RC_SVCNAME} {${_rc_cmds}}"
}

# _rc_dispatch runs the command openrc-run was given.
_rc_dispatch() {
	RC_CMD=${1-}
	case "${1-}" in
	start) _rc_start ;;
	stop) _rc_stop ;;
	restart) _rc_stop && _rc_start ;;
	status) status ;;
	describe) _rc_describe ;;
	depend) _rc_depend ;;
	"") _rc_usage; return 1 ;;
	*) _rc_extra "$@" ;;
	esac
}
