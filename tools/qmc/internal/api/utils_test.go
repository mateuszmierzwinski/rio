package api

import (
	"testing"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

func TestWireSnapshotCarriesEverySection(t *testing.T) {
	out := wireSnapshot(snapshot())
	if out.Board != "visionfive2" || out.UptimeNS != 90 || len(out.Metrics) != 2 {
		t.Fatalf("the wire snapshot is wrong: %+v", out)
	}
}

func TestWireSnapshotOfNothingIsAnEmptyListNotNil(t *testing.T) {
	out := wireSnapshot(metrics.Snapshot{Board: "b"})
	if out.Metrics == nil {
		t.Fatal("an empty snapshot's metric list is nil, which encodes as null rather than []")
	}
	if len(out.Metrics) != 0 {
		t.Fatalf("want no metrics, got %d", len(out.Metrics))
	}
}

func TestWireMetricKeepsScopeAndSource(t *testing.T) {
	r := metrics.Reading{
		Descriptor: metrics.Descriptor{Key: proto.KeyDaemonHeapBytes, Label: "Daemon heap in use",
			Unit: metrics.UnitBytes, Scope: metrics.ScopeDaemon},
		Source: "go runtime", Available: true, Value: 2048, Note: "the daemon's own heap",
	}
	m := wireMetric(r)
	// The scope is what stops a daemon's heap being read as a board's
	// memory, so losing it here would be the most plausible lie this
	// console could tell.
	if m.Scope != proto.ScopeDaemon || m.Source != "go runtime" || m.Value != 2048 {
		t.Fatalf("the metric lost its provenance: %+v", m)
	}
}

func TestWireMetricOfAnAbsentValue(t *testing.T) {
	r := metrics.Reading{
		Descriptor: metrics.Descriptor{Key: "k", Label: "L", Unit: metrics.UnitPercent, Scope: metrics.ScopeSystem},
		Source:     "/proc/stat",
		Note:       "no such file",
	}
	m := wireMetric(r)
	if m.Available || m.Value != 0 || m.Note == "" {
		t.Fatalf("an absent value crossed badly: %+v", m)
	}
}

func TestVersionTextIsTheProtocolsVersion(t *testing.T) {
	if versionText() != "1" {
		t.Fatalf("versionText() = %q, want the protocol version", versionText())
	}
}

func BenchmarkWireSnapshot(b *testing.B) {
	snap := snapshot()
	for b.Loop() {
		_ = wireSnapshot(snap)
	}
}

func BenchmarkWireMetric(b *testing.B) {
	r := snapshot().Readings[0]
	for b.Loop() {
		_ = wireMetric(r)
	}
}

func BenchmarkVersionText(b *testing.B) {
	for b.Loop() {
		_ = versionText()
	}
}

func TestWireProcessesCarriesEveryColumn(t *testing.T) {
	in := []metrics.Process{{PID: 3, PPID: 1, Name: "statsd", State: "R", MemoryBytes: 4096, AliveSec: 60, FDs: 12}}
	out := wireProcesses(in)
	want := proto.Process{PID: 3, PPID: 1, Name: "statsd", State: "R", MemoryBytes: 4096, AliveSec: 60, FDs: 12}
	if len(out) != 1 || out[0] != want {
		t.Fatalf("wireProcesses = %+v", out)
	}
}

func TestWireProcessesOfNoTableIsNil(t *testing.T) {
	if wireProcesses(nil) != nil {
		t.Fatal("no table became an empty one, which would read as a board with no processes")
	}
	if out := wireProcesses([]metrics.Process{}); out == nil || len(out) != 0 {
		t.Fatalf("an empty table = %+v", out)
	}
}

func TestWireSnapshotCarriesTheProcessNote(t *testing.T) {
	out := wireSnapshot(metrics.Snapshot{Board: "b", ProcessesNote: "/proc/ps/by-pid: gone"})
	if out.ProcessesNote != "/proc/ps/by-pid: gone" || out.Processes != nil {
		t.Fatalf("the note was lost: %+v", out)
	}
}

func BenchmarkWireProcesses(b *testing.B) {
	list := []metrics.Process{{PID: 1, Name: "init"}, {PID: 2, PPID: 1, Name: "qmcd"}}
	for b.Loop() {
		_ = wireProcesses(list)
	}
}
