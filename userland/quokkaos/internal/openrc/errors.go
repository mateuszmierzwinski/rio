// Package openrc is openrc-run: it runs an OpenRC service script
// (`#!/sbin/openrc-run`) in QuokkaOS's shell, after rc.conf and the
// service's conf.d, and dispatches start, stop, restart, status, describe
// and the script's extra commands. The default start, stop and status run
// the service's `command` under supervise-daemon (or start-stop-daemon);
// the helpers scripts call — ebegin, checkpath, service_set_value and the
// rest — are built in. See docs/openrc.md.
package openrc

import "errors"

// Errors openrc-run reports.
var (
	ErrBadName   = errors.New("not a valid service name")
	ErrBadKey    = errors.New("not a valid option name")
	errUnquoted  = errors.New("unterminated quote")
	errNoPidfile = errors.New("command_background needs a pidfile")
)

// msgNamed is the shape of most messages: what, then what is wrong.
const msgNamed = "%s: %v"
