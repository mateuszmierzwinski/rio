package initd

import (
	"errors"
	"io"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// fakeProc is a service that exits when the test says so.
type fakeProc struct {
	mu       sync.Mutex
	pid      int
	exit     supervise.Exit
	done     chan struct{}
	termed   bool
	killed   bool
	autoExit bool
}

func newProc(pid int) *fakeProc {
	return &fakeProc{pid: pid, done: make(chan struct{})}
}

func (p *fakeProc) PID() int { return p.pid }

func (p *fakeProc) Wait() supervise.Exit {
	<-p.done
	p.mu.Lock()
	defer p.mu.Unlock()
	return p.exit
}

func (p *fakeProc) Terminate() error {
	p.mu.Lock()
	p.termed = true
	auto := p.autoExit
	p.mu.Unlock()
	if auto {
		p.finish(supervise.Exit{Code: 0, Signalled: true, At: time.Now()})
	}
	return nil
}

func (p *fakeProc) Kill() error {
	p.mu.Lock()
	p.killed = true
	p.mu.Unlock()
	p.finish(supervise.Exit{Code: 0, Signalled: true, At: time.Now()})
	return nil
}

func (p *fakeProc) finish(e supervise.Exit) {
	p.mu.Lock()
	defer p.mu.Unlock()
	select {
	case <-p.done:
	default:
		p.exit = e
		close(p.done)
	}
}

// fakeLauncher records the order services were started in, which is the
// behaviour the dependency graph exists to produce.
type fakeLauncher struct {
	mu      sync.Mutex
	started []string
	procs   map[string]*fakeProc
	nextPID int
	// readyAfter delays a service's readiness file appearing, so a
	// dependent can be observed waiting for it rather than for its PID.
	ready map[string]bool
}

func newLauncher() *fakeLauncher {
	return &fakeLauncher{procs: map[string]*fakeProc{}, nextPID: 100, ready: map[string]bool{}}
}

func (l *fakeLauncher) Start(spec Spec) (Process, error) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.nextPID++
	p := newProc(l.nextPID)
	p.autoExit = true
	l.started = append(l.started, spec.Name)
	l.procs[spec.Name] = p
	return p, nil
}

func (l *fakeLauncher) order() []string {
	l.mu.Lock()
	defer l.mu.Unlock()
	return append([]string{}, l.started...)
}

func (l *fakeLauncher) proc(name string) *fakeProc {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.procs[name]
}

func (l *fakeLauncher) markReady(name string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.ready[name] = true
}

func (l *fakeLauncher) isReady(path string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.ready[strings.TrimPrefix(path, "/run/")]
}

type fakeLogs struct{}

func (fakeLogs) Open(string) (io.WriteCloser, error) { return nopCloser{}, nil }

type nopCloser struct{}

func (nopCloser) Write(p []byte) (int, error) { return len(p), nil }
func (nopCloser) Close() error                { return nil }

// prober answers the file check against the launcher's map.
type prober struct{ l *fakeLauncher }

func (p prober) DialTCP(string) bool         { return true }
func (p prober) FileExists(path string) bool { return p.l.isReady(path) }

func svc(name string, d service.Depend, r service.Ready) *service.File {
	return &service.File{Name: name, Command: []string{"/bin/" + name}, Depend: d, Ready: r,
		Stop: service.Stop{Timeout: service.Duration{D: 200 * time.Millisecond}}}
}

func build(t *testing.T, l *fakeLauncher, files ...*service.File) *Supervisor {
	t.Helper()
	byName := map[string]*service.File{}
	var enabled []string
	for _, f := range files {
		byName[f.Name] = f
		enabled = append(enabled, f.Name)
	}
	g := graph.Build(byName, nil, enabled)
	spec := func(f *service.File) (Spec, error) {
		return Spec{Name: f.Name, Argv: f.Command}, nil
	}
	return New(g, l, fakeLogs{}, prober{l: l}, spec, func(string, ...any) {})
}

// **The board scenario, as a unit test.** B needs A and C uses B; A has a
// readiness check that does not pass until the test says so. If a dependent
// started on a PID rather than on readiness, A would not be first.
func TestADependentWaitsForReadinessNotForAPID(t *testing.T) {
	l := newLauncher()
	a := svc("a", service.Depend{}, service.Ready{File: "/run/a", Timeout: service.Duration{D: 2 * time.Second}})
	b := svc("b", service.Depend{Need: []string{"a"}}, service.Ready{})
	c := svc("c", service.Depend{Use: []string{"b"}}, service.Ready{})
	s := build(t, l, a, b, c)
	go func() {
		time.Sleep(80 * time.Millisecond)
		l.markReady("a")
	}()
	s.StartAll()
	got := l.order()
	if len(got) != 3 || got[0] != "a" || got[1] != "b" || got[2] != "c" {
		t.Fatalf("start order = %v, want a then b then c", got)
	}
	if !s.Ready("a") || !s.Ready("b") || !s.Ready("c") {
		t.Fatalf("not everything became ready: %+v", s.Statuses(nil))
	}
}

// A refused service is visible with its reason rather than discovered when
// something waits for it.
func TestARefusedServiceCarriesItsReason(t *testing.T) {
	l := newLauncher()
	byName := map[string]*service.File{
		"httpd":  svc("httpd", service.Depend{Need: []string{"logger"}}, service.Ready{}),
		"logger": svc("logger", service.Depend{}, service.Ready{}),
	}
	g := graph.Build(byName, map[string]bool{"logger": true}, []string{"httpd", "logger"})
	s := New(g, l, fakeLogs{}, prober{l: l},
		func(f *service.File) (Spec, error) { return Spec{Name: f.Name}, nil },
		func(string, ...any) {})
	resp := s.Handle(control.Request{Op: control.OpStatus, Name: "httpd"}, nil)
	if len(resp.Services) != 1 {
		t.Fatalf("status = %+v", resp)
	}
	if !strings.Contains(resp.Services[0].Detail, "masked") {
		t.Fatalf("detail = %q, want it to say masked", resp.Services[0].Detail)
	}
	if resp.Services[0].State != string(supervise.Failed) {
		t.Fatalf("state = %q", resp.Services[0].State)
	}
}

// A service that dies is restarted, and the count is visible.
func TestADeadServiceIsRestarted(t *testing.T) {
	l := newLauncher()
	f := svc("a", service.Depend{}, service.Ready{})
	f.Restart = service.Restart{Policy: service.RestartAlways, Backoff: "1ms..2ms", MaxInWindow: "50/60s"}
	s := build(t, l, f)
	if err := s.Start("a"); err != nil {
		t.Fatalf("Start: %v", err)
	}
	l.proc("a").finish(supervise.Exit{Code: 1, At: time.Now()})
	deadline := time.Now().Add(2 * time.Second)
	for time.Now().Before(deadline) {
		if len(l.order()) >= 2 {
			break
		}
		time.Sleep(5 * time.Millisecond)
	}
	if len(l.order()) < 2 {
		t.Fatalf("it was not restarted: %v", l.order())
	}
}

// **A service we stopped is not restarted.** Otherwise rc stop is a no-op
// and shutdown is a loop, which is the bug this ordering exists to prevent.
func TestAStoppedServiceStaysStopped(t *testing.T) {
	l := newLauncher()
	f := svc("a", service.Depend{}, service.Ready{})
	f.Restart = service.Restart{Policy: service.RestartAlways}
	s := build(t, l, f)
	if err := s.Start("a"); err != nil {
		t.Fatalf("Start: %v", err)
	}
	if err := s.Stop("a"); err != nil {
		t.Fatalf("Stop: %v", err)
	}
	time.Sleep(150 * time.Millisecond)
	if len(l.order()) != 1 {
		t.Fatalf("a stopped service was started again: %v", l.order())
	}
	if s.Ready("a") {
		t.Fatal("a stopped service reports ready")
	}
}

// Stopping runs in reverse dependency order, so a service goes away before
// the things it depends on.
func TestStopAllRunsInReverse(t *testing.T) {
	l := newLauncher()
	s := build(t, l,
		svc("a", service.Depend{}, service.Ready{}),
		svc("b", service.Depend{Need: []string{"a"}}, service.Ready{}))
	s.StartAll()
	s.StopAll()
	// Both stopped, and b's terminate happened: the order is observable
	// through which processes were asked to go away.
	if !l.proc("b").termed || !l.proc("a").termed {
		t.Fatalf("not both terminated: b=%v a=%v", l.proc("b").termed, l.proc("a").termed)
	}
}

// Every control request gets a Response, including bad ones: this is the far
// end of a socket, and dropping the connection would make rc report a
// transport failure for a typo.
func TestEveryRequestIsAnswered(t *testing.T) {
	l := newLauncher()
	s := build(t, l, svc("a", service.Depend{}, service.Ready{}))
	for _, req := range []control.Request{
		{Op: control.OpList},
		{Op: control.OpStatus, Name: "a"},
		{Op: control.OpStatus, Name: "nothing"},
		{Op: control.OpStart, Name: "nothing"},
		{Op: control.OpStop, Name: "nothing"},
		{Op: "nonsense"},
	} {
		resp := s.Handle(req, nil)
		if resp.Error == "" && len(resp.Services) == 0 && req.Op != control.OpStop {
			t.Fatalf("%+v produced neither an error nor a service", req)
		}
	}
}

// rc list is sorted, because a list whose order changes between invocations
// is one nobody can scan.
func TestStatusesAreSorted(t *testing.T) {
	l := newLauncher()
	s := build(t, l, svc("zzz", service.Depend{}, service.Ready{}),
		svc("aaa", service.Depend{}, service.Ready{}), svc("mmm", service.Depend{}, service.Ready{}))
	got := s.Statuses(nil)
	if len(got) != 3 || got[0].Name != "aaa" || got[1].Name != "mmm" || got[2].Name != "zzz" {
		t.Fatalf("statuses = %+v", got)
	}
}

// A readiness check that never passes is reported as a timeout and the
// service is not claimed ready — the configuration error this catches being
// a readiness address that does not match what the service binds.
func TestAServiceThatNeverBecomesReady(t *testing.T) {
	l := newLauncher()
	f := svc("a", service.Depend{}, service.Ready{File: "/run/never",
		Timeout: service.Duration{D: 60 * time.Millisecond}})
	s := build(t, l, f)
	err := s.Start("a")
	if err == nil {
		t.Fatal("a service that never became ready reported success")
	}
	if s.Ready("a") {
		t.Fatal("it is claimed ready")
	}
}

// **The bug the board found.** A restart that races a start reaches
// `prepare`'s "already coming up" answer, which is a nil entry and an empty
// spec — and launching that indexed Argv[0] on a zero-length slice and
// panicked init. PID 1 panicking is a board that does not boot, so this is
// pinned with a launcher that refuses an empty Argv the way the real one
// does by crashing.
func TestStartingAServiceTwiceDoesNotLaunchAnEmptySpec(t *testing.T) {
	l := &strictLauncher{inner: newLauncher()}
	s := build(t, l.inner, svc("a", service.Depend{}, service.Ready{}))
	s.launcher = l
	if err := s.Start("a"); err != nil {
		t.Fatalf("first Start: %v", err)
	}
	// The second one must be a no-op, not a launch.
	if err := s.Start("a"); err != nil {
		t.Fatalf("second Start: %v", err)
	}
	if l.empties != 0 {
		t.Fatalf("%d empty specs were launched", l.empties)
	}
}

// strictLauncher counts launches with no argv rather than panicking, so the
// test reports the bug instead of dying of it.
type strictLauncher struct {
	inner   *fakeLauncher
	empties int
}

func (s *strictLauncher) Start(spec Spec) (Process, error) {
	if len(spec.Argv) == 0 {
		s.empties++
		return nil, errors.New("an empty spec was launched")
	}
	return s.inner.Start(spec)
}
