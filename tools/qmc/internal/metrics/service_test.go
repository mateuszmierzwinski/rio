package metrics

import (
	"errors"
	"strings"
	"testing"
)

// fakeSource is a source whose answers a test chooses: hand-written rather
// than generated, per ORG.md §6.
type fakeSource struct {
	name     string
	declares []Descriptor
	samples  []Sample
	err      error
	reads    int
}

func (f *fakeSource) Name() string            { return f.name }
func (f *fakeSource) Provides() []Descriptor  { return f.declares }
func (f *fakeSource) Read() ([]Sample, error) { f.reads++; return f.samples, f.err }

// fakeClock is a fixed uptime, so a snapshot is the same every time.
type fakeClock struct{ nanos int64 }

func (c fakeClock) UptimeNanos() int64 { return c.nanos }

// temperature is a one-metric source that answers.
func temperature(value float64) *fakeSource {
	return &fakeSource{
		name:     "/proc/thermal",
		declares: []Descriptor{{Key: "temp.celsius", Label: "Die temperature", Unit: UnitCelsius, Scope: ScopeSystem}},
		samples:  []Sample{{Key: "temp.celsius", Value: value, Note: "sensor starfive,jh7110-temp"}},
	}
}

// absentMemory is a source whose file does not exist — the board's normal
// case, and the one this design exists for.
func absentMemory() *fakeSource {
	return &fakeSource{
		name:     "/proc/meminfo",
		declares: []Descriptor{{Key: "mem.total_bytes", Label: "Memory installed", Unit: UnitBytes, Scope: ScopeSystem}},
		err:      errors.New("open /proc/meminfo: no such file or directory"),
	}
}

func collecting(t *testing.T, sources ...Source) Collector {
	t.Helper()
	c, err := New("visionfive2", fakeClock{nanos: 7}, sources...)
	if err != nil {
		t.Fatalf("New: %v", err)
	}
	return c
}

func TestCollectReportsAValueThatIsThere(t *testing.T) {
	snap := collecting(t, temperature(38.3)).Collect()
	if snap.Board != "visionfive2" || snap.UptimeNS != 7 {
		t.Fatalf("the snapshot's own fields are wrong: %+v", snap)
	}
	if len(snap.Readings) != 1 {
		t.Fatalf("want one reading, got %d", len(snap.Readings))
	}
	r := snap.Readings[0]
	if !r.Available || r.Value != 38.3 || r.Source != "/proc/thermal" {
		t.Fatalf("the reading is wrong: %+v", r)
	}
}

// The whole point of the design: a source that cannot answer produces an
// unavailable reading with the reason, never a zero.
func TestASourceThatFailsReportsUnavailableWithTheReason(t *testing.T) {
	snap := collecting(t, absentMemory()).Collect()
	r := snap.Readings[0]
	switch {
	case r.Available:
		t.Fatal("a failed source produced an available reading")
	case r.Value != 0:
		t.Fatalf("an unavailable reading carries a value: %v", r.Value)
	case !strings.Contains(r.Note, "no such file"):
		t.Fatalf("the reason was not reported: %q", r.Note)
	case r.Key != "mem.total_bytes" || r.Label == "":
		t.Fatalf("an unavailable reading lost its identity: %+v", r)
	}
}

// A metric a source declares and does not answer is reported too — a
// first /proc/stat reading does exactly this.
func TestADeclaredMetricWithNoSampleIsUnavailable(t *testing.T) {
	src := &fakeSource{
		name: "two.metrics",
		declares: []Descriptor{
			{Key: "a", Label: "A", Unit: UnitCount, Scope: ScopeSystem},
			{Key: "b", Label: "B", Unit: UnitCount, Scope: ScopeSystem},
		},
		samples: []Sample{{Key: "a", Value: 1}},
	}
	snap := collecting(t, src).Collect()
	if len(snap.Readings) != 2 {
		t.Fatalf("want a reading per declared metric, got %d", len(snap.Readings))
	}
	if !snap.Readings[0].Available || snap.Readings[1].Available {
		t.Fatalf("the wrong one is available: %+v", snap.Readings)
	}
	if snap.Readings[1].Note != ErrNoValue.Error() {
		t.Fatalf("the missing sample was not explained: %q", snap.Readings[1].Note)
	}
}

// A sample for a metric the source never declared is dropped: the
// declaration is the contract, and a console drawing an undeclared key
// would have no label or unit for it.
func TestAnUndeclaredSampleIsDropped(t *testing.T) {
	src := &fakeSource{
		name:     "surprise",
		declares: []Descriptor{{Key: "a", Label: "A", Unit: UnitCount, Scope: ScopeSystem}},
		samples:  []Sample{{Key: "a", Value: 1}, {Key: "undeclared", Value: 2}},
	}
	snap := collecting(t, src).Collect()
	if len(snap.Readings) != 1 || snap.Readings[0].Key != "a" {
		t.Fatalf("an undeclared sample reached the snapshot: %+v", snap.Readings)
	}
}

// One failing source must not cost the others: on the board, a missing
// /proc file is the normal case and the temperature still matters.
func TestOneFailingSourceDoesNotStopTheRest(t *testing.T) {
	snap := collecting(t, absentMemory(), temperature(40)).Collect()
	if len(snap.Readings) != 2 {
		t.Fatalf("want both sources reported, got %d", len(snap.Readings))
	}
	if snap.Readings[0].Available || !snap.Readings[1].Available {
		t.Fatalf("the failure spread: %+v", snap.Readings)
	}
}

func TestEverySourceIsAskedOnceAPass(t *testing.T) {
	a, b := temperature(1), temperature(2)
	b.name = "second"
	c := collecting(t, a, b)
	c.Collect()
	c.Collect()
	if a.reads != 2 || b.reads != 2 {
		t.Fatalf("sources read %d and %d times, want 2 each", a.reads, b.reads)
	}
}

func TestNewRefusesNoSources(t *testing.T) {
	if _, err := New("b", fakeClock{}, []Source{}...); !errors.Is(err, ErrNoSources) {
		t.Fatalf("a collector with nothing to collect from was built: %v", err)
	}
}

func BenchmarkCollect(b *testing.B) {
	c, err := New("visionfive2", fakeClock{}, temperature(38), absentMemory())
	if err != nil {
		b.Fatalf("New: %v", err)
	}
	for b.Loop() {
		c.Collect()
	}
}

// fakeLister is a process table a test chooses.
type fakeLister struct {
	list []Process
	err  error
}

func (f fakeLister) Name() string                  { return "/proc/ps/by-pid" }
func (f fakeLister) Processes() ([]Process, error) { return f.list, f.err }

func TestWithProcessesAttachesTheTable(t *testing.T) {
	list := []Process{{PID: 1, Name: "init", State: "R"}, {PID: 2, PPID: 1, Name: "qmcd"}}
	snap := WithProcesses(collecting(t, temperature(38.3)), fakeLister{list: list}).Collect()
	if len(snap.Processes) != 2 || snap.Processes[1].Name != "qmcd" || snap.ProcessesNote != "" {
		t.Fatalf("the table was not attached: %+v", snap)
	}
	if len(snap.Readings) != 1 || !snap.Readings[0].Available {
		t.Fatalf("the metrics were lost: %+v", snap.Readings)
	}
}

func TestWithProcessesSaysWhyThereIsNoTable(t *testing.T) {
	lister := fakeLister{err: errors.New("open /proc/ps/by-pid: no such file or directory")}
	snap := WithProcesses(collecting(t, temperature(38.3)), lister).Collect()
	if snap.Processes != nil || !strings.Contains(snap.ProcessesNote, "no such file") ||
		!strings.HasPrefix(snap.ProcessesNote, "/proc/ps/by-pid: ") {
		t.Fatalf("a failed table was not reported honestly: %+v", snap)
	}
	if len(snap.Readings) != 1 {
		t.Fatalf("a failed table cost the metrics: %+v", snap.Readings)
	}
}

func BenchmarkWithProcessesCollect(b *testing.B) {
	inner, _ := New("b", fakeClock{}, temperature(38.3))
	c := WithProcesses(inner, fakeLister{list: []Process{{PID: 1, Name: "init"}}})
	for b.Loop() {
		_ = c.Collect()
	}
}
