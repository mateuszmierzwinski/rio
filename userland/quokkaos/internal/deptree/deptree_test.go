package deptree

import (
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
)

// memFiles is an in-memory Files.
type memFiles struct {
	mtimes map[string]int64
	data   map[string][]byte
	writes int
}

func (m *memFiles) MTime(p string) int64 { return m.mtimes[p] }
func (m *memFiles) ReadFile(p string) ([]byte, error) {
	if d, ok := m.data[p]; ok {
		return d, nil
	}
	return nil, errors.New("absent")
}
func (m *memFiles) WriteFile(p string, d []byte) error { m.data[p] = d; m.writes++; return nil }

// fakeEval answers from a table and counts evaluations.
type fakeEval struct {
	deps  map[string]openrc.Deps
	calls int
}

func (f *fakeEval) Depend(script string) (openrc.Deps, error) {
	f.calls++
	name := script[strings.LastIndex(script, "/")+1:]
	if d, ok := f.deps[name]; ok {
		return d, nil
	}
	return nil, errors.New(name + ": depend failed")
}

var layout = Layout{InitD: "/etc/init.d", ConfD: "/etc/conf.d", Conf: "/etc/rc.conf", Cache: "/run/openrc/deptree.json"}

func TestTheTreeFeedsTheGraphAndIsCached(t *testing.T) {
	files := &memFiles{mtimes: map[string]int64{"/etc/init.d/net": 1, "/etc/init.d/sshd": 1, "/etc/init.d/binnacle": 1}, data: map[string][]byte{}}
	eval := &fakeEval{deps: map[string]openrc.Deps{
		"net":      {"provide": {"network"}},
		"sshd":     {"need": {"network"}, "keyword": {"-shutdown"}},
		"binnacle": {"need": {"net"}, "want": {"sshd"}, "after": {"sshd"}},
	}}
	tree := Tree{Layout: layout, Files: files, Eval: eval}
	res, errs := tree.Load([]string{"sshd", "net", "binnacle"})
	if len(errs) != 0 || len(res.Files) != 3 || res.Keywords["sshd"][0] != "-shutdown" {
		t.Fatalf("%+v %v", res, errs)
	}
	levels := graph.Build(res.Files, nil, []string{"binnacle"}).Levels()
	if got := flatten(levels); got != "net|sshd|binnacle" {
		t.Fatalf("order %s", got)
	}
	tree.Load([]string{"sshd", "net", "binnacle"})
	if eval.calls != 3 || files.writes != 1 {
		t.Fatalf("cache missed: %d evaluations, %d writes", eval.calls, files.writes)
	}
	files.mtimes["/etc/conf.d/sshd"] = 5
	tree.Load([]string{"sshd", "net", "binnacle"})
	if eval.calls != 4 {
		t.Fatalf("a conf.d change did not re-evaluate: %d", eval.calls)
	}
}

func TestAFailingDependIsReportedAndTheRestLoad(t *testing.T) {
	files := &memFiles{mtimes: map[string]int64{}, data: map[string][]byte{layout.Cache: []byte("not json")}}
	eval := &fakeEval{deps: map[string]openrc.Deps{"ok": {}}}
	res, errs := Tree{Layout: layout, Files: files, Eval: eval}.Load([]string{"ok", "broken", "../evil"})
	if len(res.Files) != 1 || len(errs) != 2 {
		t.Fatalf("%v %v", res.Files, errs)
	}
}

func flatten(levels [][]string) string {
	var all []string
	for _, l := range levels {
		all = append(all, l...)
	}
	return strings.Join(all, "|")
}

func BenchmarkLoadCached(b *testing.B) {
	files := &memFiles{mtimes: map[string]int64{}, data: map[string][]byte{}}
	tree := Tree{Layout: layout, Files: files, Eval: &fakeEval{deps: map[string]openrc.Deps{"a": {}, "b": {"need": {"a"}}}}}
	tree.Load([]string{"a", "b"})
	for b.Loop() {
		tree.Load([]string{"a", "b"})
	}
}

func TestSameEntriesAndSortedCopy(t *testing.T) {
	a := cache{Entries: map[string]entry{"x": {Stamps: map[string]int64{"f": 1}}}}
	b := cache{Entries: map[string]entry{"x": {Stamps: map[string]int64{"f": 2}}}}
	if sameEntries(a, b) || !sameEntries(a, a) || sameEntries(a, cache{}) {
		t.Fatal("sameEntries")
	}
	if strings.Join(sortedCopy([]string{"b", "a"}), "") != "ab" {
		t.Fatal("sortedCopy")
	}
}
