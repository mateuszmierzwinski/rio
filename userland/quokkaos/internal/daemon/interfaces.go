// Package daemon is the decision side of start-stop-daemon and
// supervise-daemon: what to start, what to signal and in which order, and
// what the pidfiles may be trusted to say. Processes, pidfiles and time
// are ports; internal/adapters/daemonos is their OS side.
package daemon

import (
	"io"
	"syscall"
	"time"
)

// Processes starts and signals programs.
type Processes interface {
	// Run starts a program and waits for it; its exit status.
	Run(spec Spec) (int, error)
	// StartDetached starts a program in a session of its own and does not
	// wait for it; its pid.
	StartDetached(spec Spec) (int, error)
	// Signal sends sig (0 only checks the process exists).
	Signal(pid int, sig syscall.Signal) error
	// ByName is the pids running a program, found by name (empty when the
	// system cannot say).
	ByName(name string) []int
}

// Pidfiles reads and writes pidfiles without following links.
type Pidfiles interface {
	Read(path string) (int, error)
	Write(path string, pid int) error
	Remove(path string) error
}

// Clock is time, injected so retry schedules do not slow the tests.
type Clock interface {
	Now() time.Time
	Sleep(d time.Duration)
}

// Spec is a program to run and how.
type Spec struct {
	Argv   []string
	Env    []string
	Dir    string
	User   string // user or user:group; "" keeps the caller's identity
	Umask  int    // -1 keeps the caller's
	Stdout io.Writer
	Stderr io.Writer
}

// Appender opens a log file for appending.
type Appender interface {
	Append(path string) (io.WriteCloser, error)
}
