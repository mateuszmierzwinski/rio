package boot

import (
	"errors"
	"strings"
	"sync"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// states is an in-memory state store.
type states struct {
	mu sync.Mutex
	m  map[string]openrc.State
}

func (s *states) Mark(name string, st openrc.State) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.m[name] = st
	return nil
}
func (s *states) StateOf(name string) openrc.State {
	s.mu.Lock()
	defer s.mu.Unlock()
	if st, ok := s.m[name]; ok {
		return st
	}
	return openrc.Stopped
}
func (*states) SetValue(string, string, string) error { return nil }
func (*states) Value(string, string) (string, bool)   { return "", false }
func (*states) List(openrc.State) []string            { return nil }

// runner acts like openrc-run: start marks started (unless told to
// fail), stop marks stopped; it records the order.
type runner struct {
	mu    sync.Mutex
	st    *states
	fails map[string]bool
	log   []string
}

func (r *runner) Run(name, command string) int {
	r.mu.Lock()
	r.log = append(r.log, command+" "+name)
	r.mu.Unlock()
	if command == "start" && r.fails[name] {
		_ = r.st.Mark(name, openrc.FailedSt)
		return 1
	}
	next := openrc.Started
	if command == "stop" {
		next = openrc.Stopped
	}
	_ = r.st.Mark(name, next)
	return 0
}

type changer struct{ asked string }

func (c *changer) Change(level string) error {
	c.asked = level
	if level == "bogus" {
		return errors.New("no such runlevel")
	}
	return nil
}

func svc(name string, d service.Depend) *service.File { return &service.File{Name: name, Depend: d} }

func setup(fails ...string) (*Boot, *runner, *changer) {
	st := &states{m: map[string]openrc.State{}}
	r := &runner{st: st, fails: map[string]bool{}}
	for _, f := range fails {
		r.fails[f] = true
	}
	c := &changer{}
	return New(r, st, c, func(string, ...any) {}), r, c
}

var files = map[string]*service.File{
	"net":      svc("net", service.Depend{Provide: []string{"network"}}),
	"sshd":     svc("sshd", service.Depend{Need: []string{"network"}}),
	"binnacle": svc("binnacle", service.Depend{Need: []string{"net"}, Want: []string{"sshd"}, After: []string{"sshd"}}),
	"a":        svc("a", service.Depend{Need: []string{"b"}}),
	"b":        svc("b", service.Depend{Need: []string{"a"}}),
}

func TestLevelsStartInOrderAndStopInReverse(t *testing.T) {
	b, r, _ := setup()
	b.StartGraph(graph.Build(files, nil, []string{"binnacle", "a"}), "default")
	if got := strings.Join(r.log, ","); got != "start net,start sshd,start binnacle" {
		t.Fatalf("start order %s", got)
	}
	r.log = nil
	b.StopAll()
	if got := strings.Join(r.log, ","); got != "stop binnacle,stop sshd,stop net" {
		t.Fatalf("stop order %s", got)
	}
}

func TestAFailedNeedSkipsItsDependents(t *testing.T) {
	b, r, _ := setup("net")
	b.StartGraph(graph.Build(files, nil, []string{"binnacle"}), "default")
	if strings.Contains(strings.Join(r.log, ","), "start binnacle") || strings.Contains(strings.Join(r.log, ","), "start sshd") {
		t.Fatalf("a dependent of a failed need started: %v", r.log)
	}
	st := statusOf(b, "binnacle")
	if !strings.Contains(st.Detail, "needs net") {
		t.Fatalf("detail %+v", st)
	}
}

func TestACycleIsRefusedAndListed(t *testing.T) {
	b, r, _ := setup()
	b.StartGraph(graph.Build(files, nil, []string{"a", "net"}), "default")
	if strings.Contains(strings.Join(r.log, ","), "start a") {
		t.Fatal("a cycle member started")
	}
	if st := statusOf(b, "a"); !strings.Contains(st.Detail, "cycle") && !strings.Contains(st.Detail, "->") {
		t.Fatalf("detail %+v", st)
	}
	if st := statusOf(b, "net"); st.State != "started" || st.Runlevel != "default" {
		t.Fatalf("net %+v", st)
	}
}

func TestHandle(t *testing.T) {
	b, r, c := setup()
	b.StartGraph(graph.Build(files, nil, []string{"net"}), "boot")
	if resp := b.Handle(control.Request{Op: control.OpStop, Name: "net"}); resp.Error != "" || resp.Services[0].State != "stopped" {
		t.Fatalf("stop %+v", resp)
	}
	if resp := b.Handle(control.Request{Op: control.OpRestart, Name: "net"}); resp.Error != "" {
		t.Fatalf("restart %+v", resp)
	}
	for _, req := range []control.Request{{Op: control.OpStart, Name: "nope"}, {Op: control.OpStart, Name: "../x"},
		{Op: control.OpRunlevel, Name: "bogus"}, {Op: control.OpStatus, Name: "nope"}} {
		if resp := b.Handle(req); resp.Error == "" {
			t.Errorf("%+v answered without an error", req)
		}
	}
	if b.Handle(control.Request{Op: control.OpRunlevel, Name: "default"}).Error != "" || c.asked != "default" {
		t.Fatal("runlevel change")
	}
	if len(b.Handle(control.Request{Op: control.OpList}).Services) != 3 { // net, and the refused a-b cycle
		t.Fatal("list")
	}
	_ = r
}

func TestProviderOf(t *testing.T) {
	if providerOf(files, "network") != "net" || providerOf(files, "sshd") != "sshd" || providerOf(files, "x") != "" {
		t.Fatal("providerOf")
	}
}

func BenchmarkProviderOf(b *testing.B) {
	for b.Loop() {
		providerOf(files, "network")
	}
}

func statusOf(b *Boot, name string) control.Status {
	for _, st := range b.Statuses() {
		if st.Name == name {
			return st
		}
	}
	return control.Status{}
}

func TestStopExceptKeepsWhatTheNewLevelWants(t *testing.T) {
	b, r, _ := setup()
	b.StartGraph(graph.Build(files, nil, []string{"binnacle"}), "default")
	r.log = nil
	b.StopExcept(map[string]bool{"net": true})
	if got := strings.Join(r.log, ","); got != "stop binnacle,stop sshd" {
		t.Fatalf("stopped %s", got)
	}
	r.log = nil
	b.StopAll()
	if got := strings.Join(r.log, ","); got != "stop net" {
		t.Fatalf("then %s", got)
	}
}

func TestFilterIn(t *testing.T) {
	if strings.Join(filterIn([]string{"a", "b", "c"}, map[string]bool{"b": true}), "") != "b" || filterIn([]string{"a"}, nil) != nil {
		t.Fatal("filterIn")
	}
}
