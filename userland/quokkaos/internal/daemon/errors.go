package daemon

import "errors"

// Errors the daemons report.
var (
	ErrBadRetry      = errors.New("bad --retry schedule")
	ErrBadPidfile    = errors.New("pidfile is not a regular file holding a pid above 1")
	ErrNoTarget      = errors.New("--stop needs --pidfile, --exec or --name")
	ErrNotStopped    = errors.New("process did not stop")
	ErrDiedAtOnce    = errors.New("process died right after starting")
	ErrAlreadyRuns   = errors.New("already running")
	ErrNeedsPidfile  = errors.New("--make-pidfile needs --pidfile")
	ErrNoExec        = errors.New("--start needs --exec")
	ErrBadSignalName = errors.New("unknown signal")
)

// msgNamed is the shape of most messages: what, then what is wrong.
const msgNamed = "%s: %v"
