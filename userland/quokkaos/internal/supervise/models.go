// Package supervise decides what happens when a service's process exits.
//
// It holds no process and reads no clock of its own: the decision is a
// function of the policy, the exit and the history, which is what makes the
// crash-loop arithmetic testable without waiting for real time to pass. The
// one thing it needs from outside is "what time is it", and that arrives as
// an argument.
package supervise

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// State is where a service stands.
type State string

// The states a service moves through. `Failed` is terminal by design: a
// service that has crash-looped past its limit is not retried, because the
// board has one processor and retrying for ever spends it on something that
// is not going to work.
const (
	Stopped  State = "stopped"
	Starting State = "starting"
	Ready    State = "ready"
	Stopping State = "stopping"
	Failed   State = "failed"
)

// Decision is what to do with a service that has just exited.
type Decision int

const (
	// Leave it alone: it exited the way its policy allows.
	Leave Decision = iota
	// Restart it after Delay.
	Restart
	// GiveUp means it has restarted too often in too short a window.
	GiveUp
)

// Exit is one process ending.
//
// Signalled matters because a service killed by its own stop sequence has
// not failed — it did what it was told — and a policy of `on-failure` must
// not read a SIGTERM during shutdown as a reason to start it again.
type Exit struct {
	Code      int
	Signalled bool
	At        time.Time
}

// Ok is whether this exit counts as success.
//
// Only a zero code from an unsignalled exit. A service killed by a signal
// has not completed, whatever its code field happens to hold.
func (e Exit) Ok() bool { return e.Code == 0 && !e.Signalled }

// History is one service's restart record, which is what the crash-loop
// limit is computed from.
type History struct {
	// Starts is when each start happened, oldest first, trimmed to the
	// window: an unbounded slice here is a memory leak in the one process
	// that must never exit.
	Starts []time.Time
	// Attempt counts consecutive restarts and resets when a service
	// becomes ready. Without the reset, a service that is restarted once a
	// day would eventually wait the maximum backoff for its first retry.
	Attempt int
}

// Policy is the parsed restart configuration.
type Policy struct {
	Kind        service.RestartPolicy
	First       time.Duration
	Max         time.Duration
	MaxStarts   int
	Window      time.Duration
	StopTimeout time.Duration
}
