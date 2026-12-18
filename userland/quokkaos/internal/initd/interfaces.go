// Package initd is init's supervisor: the thing that starts a runlevel in
// dependency order, keeps services running, and answers rc.
//
// Everything it touches outside itself is a port, which is what lets the
// orchestration — start order, readiness gating, restart, the control
// requests — be tested with no processes and no sockets. That matters here
// more than anywhere else in QuokkaOS: this code runs as PID 1, where a bug
// is not a failed test but a board that does not boot.
package initd

import (
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// Launcher starts a service's process.
type Launcher interface {
	Start(spec Spec) (Process, error)
}

// Process is a running service.
type Process interface {
	// PID is the process id, for rc list.
	PID() int
	// Wait blocks until it exits and reports how.
	Wait() supervise.Exit
	// Terminate asks it to stop; Kill insists.
	Terminate() error
	Kill() error
}

// Spec is everything needed to start one service.
//
// A value rather than the service file, because what gets started is the
// *resolved* form: the environment merged, the instance applied, the user
// looked up. Handing the launcher a file would make it do that work, and
// then two places would decide what a service's environment is.
type Spec struct {
	Name   string
	Argv   []string
	Env    []string
	User   string
	Dir    string // working directory; "" is the launcher's
	Stdout io.Writer
	Stderr io.Writer
}

// Logs opens a service's log.
type Logs interface {
	Open(name string) (io.WriteCloser, error)
}

// Clock is time, injected so a restart delay does not make a test slow.
type Clock interface {
	Now() int64
	Sleep(ms int64)
}
