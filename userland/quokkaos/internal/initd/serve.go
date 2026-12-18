package initd

import (
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// Statuses is every service, for rc list.
//
// Sorted by name, because a list whose order changes between invocations is
// one an operator cannot scan.
func (s *Supervisor) Statuses(runlevelOf func(string) string) []control.Status {
	s.mu.Lock()
	defer s.mu.Unlock()
	names := make([]string, 0, len(s.services))
	for name := range s.services {
		names = append(names, name)
	}
	sort.Strings(names)
	out := make([]control.Status, 0, len(names))
	for _, name := range names {
		out = append(out, s.statusOf(name, runlevelOf))
	}
	return out
}

// statusOf is one service's status. The caller holds the lock.
func (s *Supervisor) statusOf(name string, runlevelOf func(string) string) control.Status {
	e := s.services[name]
	st := control.Status{Name: name, State: string(e.state), Ready: e.ready,
		Restarts: e.restarts, LastExit: e.lastExit, Detail: e.detail}
	if e.proc != nil {
		st.PID = e.proc.PID()
	}
	if runlevelOf != nil {
		st.Runlevel = runlevelOf(name)
	}
	return st
}

// Handle answers one control request.
//
// **Every path returns a Response rather than an error**, because this is
// the far end of a socket: a request that cannot be satisfied is an answer
// to send, not a reason to drop the connection. An init that closed the
// connection on a bad request would leave rc reporting a transport failure
// for what was really a typo.
func (s *Supervisor) Handle(req control.Request, runlevelOf func(string) string) control.Response {
	switch req.Op {
	case control.OpList:
		return control.Response{Services: s.Statuses(runlevelOf)}
	case control.OpStatus:
		return s.statusResponse(req.Name, runlevelOf)
	case control.OpStart:
		return errorOf(s.Start(req.Name))
	case control.OpStop:
		return errorOf(s.Stop(req.Name))
	case control.OpRestart:
		return errorOf(s.Restart(req.Name))
	default:
		return control.Response{Error: "unknown op " + req.Op}
	}
}

// statusResponse is one service, or a refusal naming it.
func (s *Supervisor) statusResponse(name string, runlevelOf func(string) string) control.Response {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.services[name] == nil {
		return control.Response{Error: (&UnknownServiceError{Name: name}).Error()}
	}
	return control.Response{Services: []control.Status{s.statusOf(name, runlevelOf)}}
}

func errorOf(err error) control.Response {
	if err != nil {
		return control.Response{Error: err.Error()}
	}
	return control.Response{}
}

// Ready reports whether a service is up, for a test or a caller that needs
// to gate on one without reading the whole status list.
func (s *Supervisor) Ready(name string) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	e := s.services[name]
	return e != nil && e.state == supervise.Ready && e.ready
}
