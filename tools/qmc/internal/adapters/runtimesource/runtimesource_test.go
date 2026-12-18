package runtimesource

import (
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// fakeRuntime answers fixed numbers, so a test asserts on this adapter
// rather than on the allocator.
type fakeRuntime struct {
	cpus, routines int
	heap, sys      uint64
}

func (f fakeRuntime) NumCPU() int                { return f.cpus }
func (f fakeRuntime) NumGoroutine() int          { return f.routines }
func (f fakeRuntime) Memory() (heap, sys uint64) { return f.heap, f.sys }

func TestEveryDeclaredMetricIsAnswered(t *testing.T) {
	src := New(fakeRuntime{cpus: 4, routines: 7, heap: 2048, sys: 8192})
	samples, err := src.Read()
	if err != nil {
		t.Fatalf("Read: %v", err)
	}
	if len(samples) != len(src.Provides()) {
		t.Fatalf("%d samples for %d declared metrics", len(samples), len(src.Provides()))
	}
	have := map[string]float64{}
	for _, s := range samples {
		have[s.Key] = s.Value
	}
	for key, want := range map[string]float64{
		proto.KeyCPUCount: 4, proto.KeyDaemonRoutines: 7,
		proto.KeyDaemonHeapBytes: 2048, proto.KeyDaemonSysBytes: 8192,
	} {
		if have[key] != want {
			t.Fatalf("%s = %v, want %v", key, have[key], want)
		}
	}
}

// The scope is the honesty valve: the processor count is the machine's and
// the memory figures are the daemon's. Getting this wrong would report a
// process's heap as a board's memory, which is the most plausible lie this
// console could tell.
func TestTheDaemonsOwnMemoryIsScopedToTheDaemon(t *testing.T) {
	want := map[string]string{
		proto.KeyCPUCount:        proto.ScopeSystem,
		proto.KeyDaemonHeapBytes: proto.ScopeDaemon,
		proto.KeyDaemonSysBytes:  proto.ScopeDaemon,
		proto.KeyDaemonRoutines:  proto.ScopeDaemon,
	}
	for _, d := range New(fakeRuntime{}).Provides() {
		if d.Scope != want[d.Key] {
			t.Fatalf("%s is scoped %q, want %q", d.Key, d.Scope, want[d.Key])
		}
	}
}

// The note says it too, in words, because the scope is a field a reader of
// the JSON might not look at.
func TestTheDaemonsMemoryNotesSaySoInWords(t *testing.T) {
	samples, _ := New(fakeRuntime{heap: 1, sys: 2}).Read()
	for _, s := range samples {
		if s.Key != proto.KeyDaemonHeapBytes && s.Key != proto.KeyDaemonSysBytes {
			continue
		}
		if s.Note == "" {
			t.Fatalf("%s carries no note", s.Key)
		}
	}
}

func TestEveryDeclarationIsComplete(t *testing.T) {
	for _, d := range New(fakeRuntime{}).Provides() {
		if d.Key == "" || d.Label == "" || d.Unit == "" || d.Scope == "" {
			t.Fatalf("an incomplete declaration: %+v", d)
		}
	}
}

func TestNameSaysItIsTheRuntimeAndNotAFile(t *testing.T) {
	if New(fakeRuntime{}).Name() != "go runtime" {
		t.Fatalf("name = %q", New(fakeRuntime{}).Name())
	}
}

// A source that cannot fail is the point of this one: on a kernel with no
// /proc at all, these are the only numbers the daemon has.
func TestReadNeverFails(t *testing.T) {
	for _, rt := range []fakeRuntime{{}, {cpus: 1}, {cpus: 256, heap: 1 << 40}} {
		if _, err := New(rt).Read(); err != nil {
			t.Fatalf("Read(%+v): %v", rt, err)
		}
	}
}

func TestGoRuntimeAnswersPlausibleNumbers(t *testing.T) {
	rt := GoRuntime()
	if rt.NumCPU() < 1 || rt.NumGoroutine() < 1 {
		t.Fatalf("cpus = %d, goroutines = %d", rt.NumCPU(), rt.NumGoroutine())
	}
	heap, sys := rt.Memory()
	if heap == 0 || sys == 0 || heap > sys {
		t.Fatalf("heap = %d, sys = %d", heap, sys)
	}
}

func TestUptimeGrows(t *testing.T) {
	clock := NewUptime(time.Now().Add(-time.Second))
	first := clock.UptimeNanos()
	if first < int64(time.Second) {
		t.Fatalf("uptime = %d, want at least a second", first)
	}
	if clock.UptimeNanos() < first {
		t.Fatal("the uptime went backwards")
	}
}

// A clock started in the future reports a negative uptime rather than
// pretending: the board has no real-time clock, so a nonsense start is
// better reported than smoothed over.
func TestUptimeOfAClockStartedInTheFuture(t *testing.T) {
	if NewUptime(time.Now().Add(time.Hour)).UptimeNanos() >= 0 {
		t.Fatal("a start in the future reported a positive uptime")
	}
}

func BenchmarkRead(b *testing.B) {
	src := New(fakeRuntime{cpus: 4, routines: 7, heap: 2048, sys: 8192})
	for b.Loop() {
		_, _ = src.Read()
	}
}

func BenchmarkProvides(b *testing.B) {
	src := New(fakeRuntime{})
	for b.Loop() {
		_ = src.Provides()
	}
}
