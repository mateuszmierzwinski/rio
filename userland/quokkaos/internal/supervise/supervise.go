package supervise

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// Defaults applied where a service file says nothing.
//
// A second to thirty, five starts in a minute: slow enough that a service
// failing on a missing dependency does not spin, and fast enough that a
// transient failure recovers without an operator.
const (
	defaultFirst  = time.Second
	defaultMax    = 30 * time.Second
	defaultStarts = 5
	defaultWindow = 60 * time.Second
	defaultStop   = 10 * time.Second
)

// PolicyOf reads a service file's restart configuration, with defaults.
//
// It cannot fail: the file was validated when it was parsed, so an
// unparseable expression here would be a bug rather than bad input, and
// falling back to the default is the behaviour that keeps init running.
func PolicyOf(f *service.File) Policy {
	p := Policy{Kind: f.Policy(), First: defaultFirst, Max: defaultMax,
		MaxStarts: defaultStarts, Window: defaultWindow, StopTimeout: defaultStop}
	if first, max, err := service.ParseBackoff(f.Restart.Backoff); err == nil {
		p.First, p.Max = first, max
	}
	if count, window, err := service.ParseRate(f.Restart.MaxInWindow); err == nil {
		p.MaxStarts, p.Window = count, window
	}
	if f.Stop.Timeout.D > 0 {
		p.StopTimeout = f.Stop.Timeout.D
	}
	return p
}

// Judge decides what to do about an exit, and returns the updated history.
//
// **The history is returned rather than mutated** so that a caller holding a
// lock can decide and record in one place, and so a test can judge the same
// situation twice without the first call changing the second.
func Judge(p Policy, h History, e Exit) (Decision, time.Duration, History) {
	if !wantsRestart(p, e) {
		return Leave, 0, h
	}
	h = h.recordStart(e.At, p.Window)
	if len(h.Starts) > p.MaxStarts {
		return GiveUp, 0, h
	}
	h.Attempt++
	return Restart, service.NextBackoff(p.First, p.Max, h.Attempt), h
}

// wantsRestart applies the policy to one exit.
//
// `on-failure` deliberately ignores a signalled exit: a service killed by
// its own stop sequence did what it was told, and reading that as a failure
// would make shutdown start everything again.
func wantsRestart(p Policy, e Exit) bool {
	switch p.Kind {
	case service.RestartAlways:
		return true
	case service.RestartOnFailure:
		return !e.Ok() && !e.Signalled
	default:
		return false
	}
}

// recordStart adds a start and drops the ones that have left the window.
//
// Trimming here rather than on read keeps the slice bounded in the process
// that must never exit: a service restarted every second for a month would
// otherwise accumulate two and a half million timestamps.
func (h History) recordStart(at time.Time, window time.Duration) History {
	kept := make([]time.Time, 0, len(h.Starts)+1)
	for _, was := range h.Starts {
		if at.Sub(was) < window {
			kept = append(kept, was)
		}
	}
	kept = append(kept, at)
	h.Starts = kept
	return h
}

// BecameReady resets the consecutive-restart count.
//
// **Without this a long-lived service is punished for its history.** One
// that restarts once a week would reach the maximum backoff after a few
// months and then take thirty seconds to come back from a transient fault,
// for no reason an operator could see.
func (h History) BecameReady() History {
	h.Attempt = 0
	return h
}
