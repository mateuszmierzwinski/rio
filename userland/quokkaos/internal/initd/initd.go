package initd

import (
	"fmt"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ready"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// Supervisor is init's state: every service it knows and what it is doing.
type Supervisor struct {
	mu       sync.Mutex
	services map[string]*entry
	order    [][]string
	launcher Launcher
	logs     Logs
	prober   ready.Prober
	// specOf resolves a service file to what actually gets started. Injected
	// because resolving it needs the environment, conf.d and the user
	// database, none of which the supervisor should know about.
	specOf func(*service.File) (Spec, error)
	log    func(string, ...any)
}

// New builds a supervisor over an already-resolved graph.
//
// The graph is passed in rather than built here because refusals — a cycle, a
// masked dependency — are decided before anything starts, and a service that
// will never start should be visible to `rc list` with its reason rather than
// discovered when something waits for it.
func New(g *graph.Graph, launcher Launcher, logs Logs, prober ready.Prober,
	specOf func(*service.File) (Spec, error), log func(string, ...any)) *Supervisor {
	s := &Supervisor{services: map[string]*entry{}, order: g.Levels(), launcher: launcher,
		logs: logs, prober: prober, specOf: specOf, log: log}
	for name, f := range g.Files() {
		s.services[name] = &entry{file: f, policy: supervise.PolicyOf(f), state: supervise.Stopped}
	}
	for name, why := range g.Refused() {
		if e := s.services[name]; e != nil {
			e.state, e.detail = supervise.Failed, why.Error()
		}
	}
	return s
}

// StartAll starts every level in turn, each level's services in parallel.
//
// **A level waits for readiness, not for a PID.** That is the single
// behaviour the dependency graph exists to provide, and the reason this
// waits on a WaitGroup of goroutines that each include their own readiness
// check rather than starting everything and polling afterwards.
func (s *Supervisor) StartAll() {
	for i, level := range s.order {
		var wg sync.WaitGroup
		for _, name := range level {
			wg.Add(1)
			go func(name string) {
				defer wg.Done()
				if err := s.Start(name); err != nil {
					s.log("init: %s did not start: %v", name, err)
				}
			}(name)
		}
		wg.Wait()
		s.log("init: level %d of %d is up", i+1, len(s.order))
	}
}

// Start launches one service and waits for it to become ready.
//
// Returns once the service is ready or has failed, so a caller that needs it
// running can rely on that having been decided.
func (s *Supervisor) Start(name string) error {
	e, spec, err := s.prepare(name)
	if err != nil {
		return err
	}
	/* **The "nothing to do" case, which a sentinel return hid.**
	 *
	 * `prepare` answers `(nil, Spec{}, nil)` for a service that is already
	 * up or already coming up — and the first version launched that empty
	 * spec anyway, so `Argv[0]` indexed a zero-length slice and init
	 * panicked. It took the board to find it: the path is only reached when
	 * a restart races a start, which no unit test here was doing.
	 *
	 * The lesson is the shape rather than the line. A function that returns
	 * "nothing to do" as a nil-and-no-error is a protocol the caller has to
	 * remember, and this caller did not. */
	if e == nil {
		return nil
	}
	proc, err := s.launcher.Start(spec)
	if err != nil {
		s.fail(name, err.Error())
		return err
	}
	s.attach(e, proc)
	go s.reap(name, proc)
	return s.awaitReady(name, e, proc)
}

// prepare takes the lock, checks the service may start, and resolves its
// spec. Split out so `Start` holds no lock while it launches a process or
// waits for readiness — both of which can take seconds, and neither of which
// may block `rc list`.
func (s *Supervisor) prepare(name string) (*entry, Spec, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	e := s.services[name]
	if e == nil {
		return nil, Spec{}, fmt.Errorf("%s: no such service", name)
	}
	if e.detail != "" && e.state == supervise.Failed {
		return nil, Spec{}, fmt.Errorf("%s: %s", name, e.detail)
	}
	if e.state == supervise.Ready || e.state == supervise.Starting {
		return nil, Spec{}, nil // already up or coming up: not an error
	}
	spec, err := s.specOf(e.file)
	if err != nil {
		return nil, Spec{}, err
	}
	if out, err := s.logs.Open(name); err == nil {
		spec.Stdout, spec.Stderr = out, out
	}
	e.state = supervise.Starting
	return e, spec, nil
}

// attach records a started process against its entry.
func (s *Supervisor) attach(e *entry, proc Process) {
	if e == nil {
		return
	}
	s.mu.Lock()
	defer s.mu.Unlock()
	e.proc = proc
	e.ready = false
}

// awaitReady runs the service's readiness check and records the outcome.
func (s *Supervisor) awaitReady(name string, e *entry, proc Process) error {
	if e == nil {
		return nil
	}
	check := ready.Of(e.file)
	alive := func() bool { return s.stateOf(name) != supervise.Stopped }
	err := ready.Wait(s.prober, check, alive, time.Now, time.Sleep)
	s.mu.Lock()
	defer s.mu.Unlock()
	if err != nil {
		e.detail = err.Error()
		return fmt.Errorf("%s: %w", name, err)
	}
	e.state, e.ready, e.detail = supervise.Ready, true, ""
	e.history = e.history.BecameReady()
	_ = proc
	return nil
}

// stateOf reads one service's state under the lock.
func (s *Supervisor) stateOf(name string) supervise.State {
	s.mu.Lock()
	defer s.mu.Unlock()
	if e := s.services[name]; e != nil {
		return e.state
	}
	return supervise.Stopped
}

// fail records that a service could not be started.
func (s *Supervisor) fail(name, why string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if e := s.services[name]; e != nil {
		e.state, e.detail, e.ready = supervise.Failed, why, false
	}
}
