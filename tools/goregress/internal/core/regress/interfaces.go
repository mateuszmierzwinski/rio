// Package regress is the Go regression suite's core (plan B6): the checks
// that what works on the board today still works, and the runner that turns
// them into a report. It knows nothing of SSH, HTTP or the bridge relay: those
// are adapters behind the ports below (CLAUDE.md Rule 1.2).
package regress

// mockgen through Bazel (Rule 17.1): regenerates mocks/ from this file.
//go:generate bash ../../../gen_mocks.sh

import (
	"context"
	"time"
)

// Board runs programs on the board under test.
type Board interface {
	// Run runs command through the board's shell and waits for it.
	Run(ctx context.Context, command string) (CommandResult, error)
	// RunTerminal runs command on a terminal (a pty), plays steps in order
	// and returns everything the program drew. A step whose WaitFor does not
	// appear within its share of ctx's deadline fails the call.
	RunTerminal(ctx context.Context, command string, steps []TerminalStep) (string, error)
}

// Prober asks a board's HTTP endpoints.
type Prober interface {
	// Get fetches url and returns the status code and the body.
	Get(ctx context.Context, url string) (int, []byte, error)
}

// Power cycles the board's power (the bridge relay).
type Power interface {
	// Cycle cuts the power, waits, and restores it.
	Cycle(ctx context.Context) error
}

// Clock is the time source of the runner, so tests do not wait for real.
type Clock interface {
	Now() time.Time
	Sleep(ctx context.Context, d time.Duration) error
}

// Check is one independent check of the baseline.
type Check interface {
	Name() string
	Run(ctx context.Context) Result
}

// Suite runs every check of the baseline and reports.
type Suite interface {
	// Run optionally power-cycles and waits for the board, then runs every
	// check; the report says what passed. err is set only when the board
	// could not be reached at all.
	Run(ctx context.Context, opts RunOptions) (Report, error)
}
