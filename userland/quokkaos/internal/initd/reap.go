package initd

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// reap waits for one process and applies its restart policy.
//
// **Goroutine ownership.** One of these exists per running service and is
// owned by the `Start` that spawned it. It ends when the process it is
// waiting on exits and either the policy says leave it, the policy says give
// up, or it has handed over to a fresh `Start` — so exactly one reaper is
// alive per service at any time, and none is left behind by a stop.
//
// This is not the only reaping init does: orphans reparented to PID 1 are
// collected by the composition root's wait loop, because they have no entry
// here to belong to.
func (s *Supervisor) reap(name string, proc Process) {
	exit := proc.Wait()
	decision, delay, stopping := s.record(name, exit)
	if stopping || decision == supervise.Leave {
		return
	}
	if decision == supervise.GiveUp {
		s.log("init: %s restarted too often and is left stopped", name)
		return
	}
	s.log("init: %s exited %d; restarting in %v", name, exit.Code, delay)
	time.Sleep(delay)
	if err := s.Start(name); err != nil {
		s.log("init: %s could not be restarted: %v", name, err)
	}
}

// record applies the exit to the entry and says what to do, under the lock.
//
// The third return says the service was being stopped on purpose, which is
// the one case where no policy applies: a service we asked to go away did
// what it was told, and restarting it would make `rc stop` a no-op and
// shutdown a loop.
func (s *Supervisor) record(name string, exit supervise.Exit) (supervise.Decision, time.Duration, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	e := s.services[name]
	if e == nil {
		return supervise.Leave, 0, true
	}
	e.lastExit, e.ready, e.proc = exit.Code, false, nil
	if e.state == supervise.Stopping {
		e.state = supervise.Stopped
		return supervise.Leave, 0, true
	}
	decision, delay, history := supervise.Judge(e.policy, e.history, exit)
	e.history = history
	switch decision {
	case supervise.Restart:
		/* **Stopped, not Starting.** The process is dead and nothing will
		 * start for the length of the backoff, so Starting is a lie — and a
		 * costly one: the reaper's own call to `Start` then found the
		 * service "already coming up" and did nothing, which is how the
		 * empty-spec panic and a silently broken restart were the same bug
		 * wearing two faces. The state a reader sees now matches what is
		 * true. */
		e.restarts++
		e.state = supervise.Stopped
	case supervise.GiveUp:
		e.state, e.detail = supervise.Failed, "restarted too often in too short a window"
	default:
		e.state = supervise.Stopped
	}
	return decision, delay, false
}

// Stop asks a service to go away, and insists after its stop timeout.
//
// SIGTERM then SIGKILL, which is the contract the service file's
// `[stop] timeout` describes. The state is set to Stopping *before* the
// signal, so the reaper that is already waiting sees it and does not treat
// the exit as a failure to restart — the ordering being the whole reason
// this is not simply a kill.
func (s *Supervisor) Stop(name string) error {
	proc, timeout, err := s.beginStop(name)
	if err != nil || proc == nil {
		return err
	}
	if err := proc.Terminate(); err != nil {
		return err
	}
	deadline := time.Now().Add(timeout)
	for s.stateOf(name) != supervise.Stopped {
		if time.Now().After(deadline) {
			s.log("init: %s did not stop in %v; killing it", name, timeout)
			return proc.Kill()
		}
		time.Sleep(20 * time.Millisecond)
	}
	return nil
}

// beginStop marks the service as stopping and hands back its process.
func (s *Supervisor) beginStop(name string) (Process, time.Duration, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	e := s.services[name]
	if e == nil {
		return nil, 0, &UnknownServiceError{Name: name}
	}
	if e.proc == nil {
		e.state = supervise.Stopped
		return nil, 0, nil
	}
	e.state = supervise.Stopping
	return e.proc, e.policy.StopTimeout, nil
}

// StopAll stops everything in reverse dependency order.
//
// Reverse, so a service is stopped before the things it depends on: stopping
// a database before its clients means every client logs a page of errors on
// the way out, which buries whatever the actual reason for the shutdown was.
func (s *Supervisor) StopAll() {
	for i := len(s.order) - 1; i >= 0; i-- {
		for _, name := range s.order[i] {
			if err := s.Stop(name); err != nil {
				s.log("init: %s did not stop cleanly: %v", name, err)
			}
		}
	}
}

// Restart stops and starts, which is what rc restart means.
func (s *Supervisor) Restart(name string) error {
	if err := s.Stop(name); err != nil {
		return err
	}
	return s.Start(name)
}

// fileOf is one service's parsed file, for a caller that needs its
// declaration rather than its state.
func (s *Supervisor) fileOf(name string) *service.File {
	s.mu.Lock()
	defer s.mu.Unlock()
	if e := s.services[name]; e != nil {
		return e.file
	}
	return nil
}
