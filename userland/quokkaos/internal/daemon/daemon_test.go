package daemon

import (
	"errors"
	"io"
	"strings"
	"syscall"
	"testing"
	"time"
)

// fakeProcs pretends to run programs; a pid dies after deadAfter signals
// of the kinds listed in killedBy.
type fakeProcs struct {
	runs     []Spec
	detached []Spec
	alive    map[int]bool
	killedBy map[syscall.Signal]bool
	sent     []syscall.Signal
	byName   []int
	code     int
}

func (f *fakeProcs) Run(s Spec) (int, error) { f.runs = append(f.runs, s); return f.code, nil }
func (f *fakeProcs) StartDetached(s Spec) (int, error) {
	f.detached = append(f.detached, s)
	f.alive[500] = true
	return 500, nil
}
func (f *fakeProcs) Signal(pid int, sig syscall.Signal) error {
	if sig != 0 {
		f.sent = append(f.sent, sig)
		if f.killedBy[sig] {
			f.alive[pid] = false
		}
	}
	if f.alive[pid] {
		return nil
	}
	return syscall.ESRCH
}
func (f *fakeProcs) ByName(string) []int { return f.byName }

type fakePids struct{ m map[string]int }

func (p *fakePids) Read(path string) (int, error) {
	if pid, ok := p.m[path]; ok {
		return pid, nil
	}
	return 0, errors.New("none")
}
func (p *fakePids) Write(path string, pid int) error { p.m[path] = pid; return nil }
func (p *fakePids) Remove(path string) error         { delete(p.m, path); return nil }

// fakeClock advances only when slept on.
type fakeClock struct{ at time.Time }

func (c *fakeClock) Now() time.Time        { return c.at }
func (c *fakeClock) Sleep(d time.Duration) { c.at = c.at.Add(d) }

type nopFiles struct{}

func (nopFiles) Append(string) (io.WriteCloser, error) { return nopWriter{}, nil }

type nopWriter struct{}

func (nopWriter) Write(p []byte) (int, error) { return len(p), nil }
func (nopWriter) Close() error                { return nil }

func newSSD() (SSD, *fakeProcs, *fakePids, *strings.Builder) {
	procs := &fakeProcs{alive: map[int]bool{}, killedBy: map[syscall.Signal]bool{}}
	pids := &fakePids{m: map[string]int{}}
	log := &strings.Builder{}
	return SSD{Procs: procs, Pids: pids, Clock: &fakeClock{}, Files: nopFiles{},
		Log: func(f string, a ...any) { log.WriteString(f + "\n") }}, procs, pids, log
}

func TestBackgroundStartWritesThePidfile(t *testing.T) {
	ssd, procs, pids, _ := newSSD()
	code := ssd.Start(SSDOptions{Exec: "/usr/bin/d", Args: []string{"-x"}, Pidfile: "/run/d.pid", MakePid: true,
		Background: true, User: "www", Stdout: "/var/log/d.log", Umask: -1})
	if code != ExitOK || pids.m["/run/d.pid"] != 500 || procs.detached[0].User != "www" || procs.detached[0].Stdout == nil {
		t.Fatalf("code %d pids %v detached %+v", code, pids.m, procs.detached)
	}
	if strings.Join(procs.detached[0].Argv, " ") != "/usr/bin/d -x" {
		t.Fatalf("argv %v", procs.detached[0].Argv)
	}
	if code := ssd.Start(SSDOptions{Exec: "/usr/bin/d", Pidfile: "/run/d.pid", Background: true}); code != ExitRunning {
		t.Fatalf("second start: %d", code)
	}
}

func TestForegroundStartAndUsageErrors(t *testing.T) {
	ssd, procs, _, _ := newSSD()
	procs.code = 7
	if code := ssd.Start(SSDOptions{Exec: "/bin/false"}); code != 7 {
		t.Fatalf("foreground: %d", code)
	}
	for _, o := range []SSDOptions{{}, {Exec: "/x", MakePid: true}} {
		if code := ssd.Start(o); code != ExitUsage {
			t.Errorf("%+v: %d", o, code)
		}
	}
}

func TestADaemonThatDiesAtOnceFailsWithWait(t *testing.T) {
	ssd, procs, _, _ := newSSD()
	ssd.Procs = &dyingProcs{procs}
	if code := ssd.Start(SSDOptions{Exec: "/x", Background: true, Wait: time.Second}); code != ExitFailed {
		t.Fatalf("code %d", code)
	}
}

// dyingProcs starts processes that are already dead.
type dyingProcs struct{ *fakeProcs }

func (d *dyingProcs) StartDetached(s Spec) (int, error) { return 600, nil }

func TestStopFollowsTheSchedule(t *testing.T) {
	ssd, procs, pids, _ := newSSD()
	pids.m["/run/d.pid"], procs.alive[42] = 42, true
	procs.killedBy[syscall.SIGKILL] = true
	if code := ssd.Stop(SSDOptions{Pidfile: "/run/d.pid", Retry: "TERM/2/KILL/1"}); code != ExitOK {
		t.Fatalf("code %d", code)
	}
	if len(procs.sent) != 2 || procs.sent[0] != syscall.SIGTERM || procs.sent[1] != syscall.SIGKILL {
		t.Fatalf("sent %v", procs.sent)
	}
	procs.alive[42], procs.sent = true, nil
	procs.killedBy = map[syscall.Signal]bool{}
	if code := ssd.Stop(SSDOptions{Pidfile: "/run/d.pid", Retry: "1"}); code != ExitFailed {
		t.Fatalf("unkillable: %d", code)
	}
}

func TestStopOfNothingSucceedsAndByNameWorks(t *testing.T) {
	ssd, procs, _, _ := newSSD()
	if code := ssd.Stop(SSDOptions{Pidfile: "/run/none.pid"}); code != ExitOK {
		t.Fatalf("nothing: %d", code)
	}
	procs.byName, procs.alive[77] = []int{77}, true
	procs.killedBy[syscall.SIGTERM] = true
	if code := ssd.Stop(SSDOptions{Exec: "/usr/sbin/sshd"}); code != ExitOK || len(procs.sent) != 1 {
		t.Fatalf("by name: %d %v", code, procs.sent)
	}
	if code := ssd.Stop(SSDOptions{}); code != ExitUsage {
		t.Fatalf("no target: %d", code)
	}
	if code := ssd.Stop(SSDOptions{Exec: "/x", Signal: "BOGUS"}); code != ExitOK && code != ExitUsage {
		t.Fatalf("bad signal: %d", code)
	}
}

func TestParseRetryAndSignal(t *testing.T) {
	steps, err := ParseRetry("TERM/30/KILL/5", syscall.SIGTERM)
	if err != nil || len(steps) != 2 || steps[0].Wait != 30*time.Second || steps[1].Signal != syscall.SIGKILL {
		t.Fatalf("%v %v", steps, err)
	}
	steps, _ = ParseRetry("", syscall.SIGHUP)
	if steps[0].Signal != syscall.SIGHUP || steps[0].Wait != 5*time.Second {
		t.Fatalf("default %v", steps)
	}
	for _, bad := range []string{"TERM", "TERM/x", "NOPE/5", "TERM/99999"} {
		if _, err := ParseRetry(bad, syscall.SIGTERM); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
	for in, want := range map[string]syscall.Signal{"9": syscall.SIGKILL, "SIGTERM": syscall.SIGTERM, "hup": syscall.SIGHUP} {
		if got, err := ParseSignal(in); err != nil || got != want {
			t.Errorf("%q: %v %v", in, got, err)
		}
	}
}

func BenchmarkParseRetry(b *testing.B) {
	for b.Loop() {
		_, _ = ParseRetry("TERM/30/KILL/5", syscall.SIGTERM)
	}
}

func TestSuperviseOptionsBecomeAServiceFile(t *testing.T) {
	o := SuperviseOptions{Name: "binnacle", Command: []string{"/usr/bin/binnacle", "-x"}, User: "binnacle",
		ReadyTCP: ":8131", ReadyTimeout: "20", RespawnDelay: "2s", RespawnMax: 3, RespawnPolicy: "always", StopTimeout: "15s"}
	f, err := o.File()
	if err != nil {
		t.Fatal(err)
	}
	if f.Restart.Backoff != "2s..2s" || f.Restart.MaxInWindow != "3/60s" || f.Ready.Timeout.D != 20*time.Second ||
		f.Stop.Timeout.D != 15*time.Second || f.Ready.TCP != ":8131" || f.User != "binnacle" {
		t.Fatalf("%+v", f)
	}
	bad := []SuperviseOptions{
		{Name: "x", Command: []string{"sleep"}},
		{Name: "x", Command: []string{"/x"}, RespawnPolicy: "sometimes"},
		{Name: "x", Command: []string{"/x"}, ReadyTCP: ":1", ReadyFile: "/r"},
		{Name: "x", Command: []string{"/x"}, RespawnDelay: "soon"},
		{Name: "x", Command: []string{"/x"}, StopTimeout: "-5s"},
	}
	for _, o := range bad {
		if _, err := o.File(); err == nil {
			t.Errorf("%+v accepted", o)
		}
	}
}

func TestSupervisorStatus(t *testing.T) {
	procs := &fakeProcs{alive: map[int]bool{9: true}}
	pids := &fakePids{m: map[string]int{"/run/a.pid": 9, "/run/b.pid": 10}}
	if SupervisorStatus(pids, procs, "/run/a.pid") != 0 || SupervisorStatus(pids, procs, "/run/b.pid") != 32 ||
		SupervisorStatus(pids, procs, "/run/c.pid") != 3 {
		t.Fatal("status")
	}
}

func TestBackoffOfAndOrDefault(t *testing.T) {
	if backoffOf("") != "" || backoffOf("1s..9s") != "1s..9s" || backoffOf("3s") != "3s..3s" {
		t.Fatal("backoffOf")
	}
	if orDefault("", "x") != "x" || orDefault("y", "x") != "y" {
		t.Fatal("orDefault")
	}
}
