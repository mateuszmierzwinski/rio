package api

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// fakeCollector answers with a snapshot a test chose.
type fakeCollector struct {
	snap  metrics.Snapshot
	calls int
}

func (f *fakeCollector) Collect() metrics.Snapshot {
	f.calls++
	return f.snap
}

// fakeClock is a fixed uptime.
type fakeClock struct{ nanos int64 }

func (c fakeClock) UptimeNanos() int64 { return c.nanos }

// snapshot is one available reading and one that is not.
func snapshot() metrics.Snapshot {
	return metrics.Snapshot{
		Board:    "visionfive2",
		UptimeNS: 90,
		Readings: []metrics.Reading{
			{Descriptor: metrics.Descriptor{Key: proto.KeyTempCelsius, Label: "Die temperature",
				Unit: metrics.UnitCelsius, Scope: metrics.ScopeSystem},
				Source: "/proc/thermal", Available: true, Value: 38.3, Note: "sensor x"},
			{Descriptor: metrics.Descriptor{Key: proto.KeyMemTotalBytes, Label: "Memory installed",
				Unit: metrics.UnitBytes, Scope: metrics.ScopeSystem},
				Source: "/proc/meminfo", Available: false, Note: "no such file"},
		},
	}
}

func handler(t *testing.T) (Handler, *fakeCollector) {
	t.Helper()
	collector := &fakeCollector{snap: snapshot()}
	return New(collector, fakeClock{nanos: 90}), collector
}

func get(h Handler, path string) Response {
	return h.Handle(Request{Method: MethodGet, Path: path})
}

func TestMetricsAnswersASnapshot(t *testing.T) {
	h, collector := handler(t)
	resp := get(h, proto.PathMetrics)
	if resp.Status != StatusOK || resp.ContentType != proto.ContentType {
		t.Fatalf("the reply's envelope is wrong: %d %q", resp.Status, resp.ContentType)
	}
	snap, err := proto.DecodeSnapshot(resp.Body)
	if err != nil {
		t.Fatalf("the body is not a snapshot: %v", err)
	}
	if collector.calls != 1 {
		t.Fatalf("the collector was asked %d times, want once", collector.calls)
	}
	if snap.Board != "visionfive2" || snap.UptimeNS != 90 || len(snap.Metrics) != 2 {
		t.Fatalf("the snapshot is wrong: %+v", snap)
	}
}

func TestAnUnavailableMetricCrossesTheControllerAsUnavailable(t *testing.T) {
	h, _ := handler(t)
	snap, err := proto.DecodeSnapshot(get(h, proto.PathMetrics).Body)
	if err != nil {
		t.Fatalf("decode: %v", err)
	}
	m, ok := snap.Find(proto.KeyMemTotalBytes)
	if !ok {
		t.Fatal("the unavailable metric was dropped instead of reported")
	}
	if m.Available || m.Value != 0 || !strings.Contains(m.Note, "no such file") {
		t.Fatalf("the unavailable metric was not reported honestly: %+v", m)
	}
}

func TestHealthAnswersTheUptime(t *testing.T) {
	h, _ := handler(t)
	resp := get(h, proto.PathHealth)
	if resp.Status != StatusOK {
		t.Fatalf("status %d", resp.Status)
	}
	health, err := proto.DecodeHealth(resp.Body)
	if err != nil || !health.OK || health.UptimeNS != 90 {
		t.Fatalf("health is wrong: %+v (%v)", health, err)
	}
}

func TestAnUnknownPathIsRefusedWithoutEchoingIt(t *testing.T) {
	h, _ := handler(t)
	probe := "/v1/<script>alert(1)</script>"
	resp := h.Handle(Request{Method: MethodGet, Path: probe})
	if resp.Status != StatusNotFound {
		t.Fatalf("status %d, want %d", resp.Status, StatusNotFound)
	}
	if strings.Contains(string(resp.Body), "script") || strings.Contains(string(resp.Body), probe) {
		t.Fatalf("the refusal echoed the request: %s", resp.Body)
	}
}

func TestAMethodThatIsNotGetIsRefused(t *testing.T) {
	h, collector := handler(t)
	for _, method := range []string{"POST", "PUT", "DELETE", "HEAD", "OPTIONS", "get", ""} {
		resp := h.Handle(Request{Method: method, Path: proto.PathMetrics})
		if resp.Status != StatusMethodNotAllowed {
			t.Fatalf("%q answered %d, want %d", method, resp.Status, StatusMethodNotAllowed)
		}
	}
	if collector.calls != 0 {
		t.Fatalf("a refused method still collected %d times", collector.calls)
	}
}

// The method is checked before the path, so probing for endpoints with
// something other than GET cannot tell which ones exist.
func TestARefusedMethodTellsNothingAboutWhichPathsExist(t *testing.T) {
	h, _ := handler(t)
	known := h.Handle(Request{Method: "POST", Path: proto.PathMetrics})
	unknown := h.Handle(Request{Method: "POST", Path: "/v1/secret"})
	if known.Status != unknown.Status || string(known.Body) != string(unknown.Body) {
		t.Fatalf("a known and an unknown path answered differently: %s / %s", known.Body, unknown.Body)
	}
}

func TestEveryAnswerIsJSONIncludingTheRefusals(t *testing.T) {
	h, _ := handler(t)
	for _, resp := range []Response{
		get(h, proto.PathMetrics),
		get(h, proto.PathHealth),
		get(h, "/nope"),
		h.Handle(Request{Method: "POST", Path: proto.PathMetrics}),
	} {
		if resp.ContentType != proto.ContentType {
			t.Fatalf("content type %q", resp.ContentType)
		}
		if _, err := proto.DecodeFault(resp.Body); err != nil && resp.Status != StatusOK {
			t.Fatalf("a refusal is not a fault document: %s", resp.Body)
		}
	}
}

func TestPathsNamesEveryEndpoint(t *testing.T) {
	h, _ := handler(t)
	paths, ok := h.(interface{ Paths() []string })
	if !ok {
		t.Fatal("the controller does not report its own paths")
	}
	if len(paths.Paths()) != 2 {
		t.Fatalf("want two endpoints, got %v", paths.Paths())
	}
}

func BenchmarkHandleMetrics(b *testing.B) {
	h := New(&fakeCollector{snap: snapshot()}, fakeClock{})
	req := Request{Method: MethodGet, Path: proto.PathMetrics}
	for b.Loop() {
		_ = h.Handle(req)
	}
}
