package proto

import (
	"errors"
	"strings"
	"testing"
)

// sampleSnapshot is a snapshot with one available metric and one that is
// not — the pair every test here needs, because the absent one is what
// this contract exists to carry.
func sampleSnapshot() Snapshot {
	return Snapshot{
		Board:    "visionfive2",
		UptimeNS: 1_500_000_000,
		Metrics: []Metric{
			{Key: KeyTempCelsius, Label: "Die temperature", Unit: UnitCelsius,
				Scope: ScopeSystem, Source: "/proc/thermal", Available: true, Value: 38.299},
			{Key: KeyCPUBusyPercent, Label: "Processors busy", Unit: UnitPercent,
				Scope: ScopeSystem, Source: "/proc/stat", Available: false,
				Note: "open /proc/stat: no such file or directory"},
		},
	}
}

func TestEncodeSnapshotStampsTheVersion(t *testing.T) {
	data, err := EncodeSnapshot(Snapshot{Board: "b"})
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	if !strings.Contains(string(data), `"api":1`) {
		t.Fatalf("the version is not on the wire: %s", data)
	}
}

func TestSnapshotSurvivesTheRoundTrip(t *testing.T) {
	data, err := EncodeSnapshot(sampleSnapshot())
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	back, err := DecodeSnapshot(data)
	if err != nil {
		t.Fatalf("decode: %v", err)
	}
	if back.Board != "visionfive2" || len(back.Metrics) != 2 {
		t.Fatalf("snapshot came back wrong: %+v", back)
	}
	if !back.Metrics[0].Available || back.Metrics[1].Available {
		t.Fatalf("availability did not survive: %+v", back.Metrics)
	}
}

// The note is what tells a person why a metric has no value, so losing it
// in transit would turn an explained absence into an unexplained one.
func TestTheReasonForAnAbsentValueSurvives(t *testing.T) {
	data, _ := EncodeSnapshot(sampleSnapshot())
	back, err := DecodeSnapshot(data)
	if err != nil {
		t.Fatalf("decode: %v", err)
	}
	if !strings.Contains(back.Metrics[1].Note, "no such file") {
		t.Fatalf("the reason was lost: %q", back.Metrics[1].Note)
	}
}

func TestDecodeRefusesAnotherVersion(t *testing.T) {
	_, err := DecodeSnapshot([]byte(`{"api":99,"board":"x"}`))
	var mismatch *ErrVersion
	if !errors.As(err, &mismatch) {
		t.Fatalf("a v99 document was accepted or misreported: %v", err)
	}
	if mismatch.Got != 99 || !strings.Contains(mismatch.Error(), "v99") {
		t.Fatalf("the error does not name both versions: %v", mismatch)
	}
}

func TestDecodeRefusesAVersionlessDocument(t *testing.T) {
	if _, err := DecodeSnapshot([]byte(`{"board":"x"}`)); err == nil {
		t.Fatal("a document with no version was accepted")
	}
}

func TestDecodeRefusesRubbish(t *testing.T) {
	if _, err := DecodeSnapshot([]byte("not json at all")); err == nil {
		t.Fatal("rubbish was accepted")
	}
}

func TestDecodeRefusesAnOversizedDocument(t *testing.T) {
	huge := make([]byte, MaxBody+1)
	if _, err := DecodeSnapshot(huge); !errors.Is(err, ErrTooLarge) {
		t.Fatalf("an oversized document was not refused as oversized: %v", err)
	}
}

func TestHealthRoundTripCarriesNoVersionOfTheBuild(t *testing.T) {
	data, err := EncodeHealth(Health{OK: true, UptimeNS: 42})
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	// Rule 28.3: a build version must not reach an anonymous caller, and
	// every caller of this API is one.
	for _, forbidden := range []string{"version", "qmcd/", "build"} {
		if strings.Contains(strings.ToLower(string(data)), forbidden) {
			t.Fatalf("health leaks %q: %s", forbidden, data)
		}
	}
	back, err := DecodeHealth(data)
	if err != nil || !back.OK || back.UptimeNS != 42 {
		t.Fatalf("health came back wrong: %+v (%v)", back, err)
	}
}

func TestFaultRoundTrip(t *testing.T) {
	data, err := EncodeFault("no such endpoint")
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	back, err := DecodeFault(data)
	if err != nil || back.Error != "no such endpoint" {
		t.Fatalf("fault came back wrong: %+v (%v)", back, err)
	}
}

func TestFindAnswersNoForAKeyThatIsNotThere(t *testing.T) {
	snap := sampleSnapshot()
	if _, ok := snap.Find(KeyMemUsedBytes); ok {
		t.Fatal("a key the snapshot does not carry was found")
	}
	m, ok := snap.Find(KeyTempCelsius)
	if !ok || m.Value == 0 {
		t.Fatalf("the temperature was not found: %+v", m)
	}
}

func TestDescribeSaysWhyAValueIsMissing(t *testing.T) {
	snap := sampleSnapshot()
	if text := Describe(snap.Metrics[1]); !strings.Contains(text, "unavailable") ||
		!strings.Contains(text, "no such file") {
		t.Fatalf("an absent value was described as if it had one: %q", text)
	}
	if text := Describe(snap.Metrics[0]); !strings.Contains(text, "38.299") {
		t.Fatalf("a value was not described: %q", text)
	}
}

func BenchmarkEncodeSnapshot(b *testing.B) {
	snap := sampleSnapshot()
	for b.Loop() {
		_, _ = EncodeSnapshot(snap)
	}
}

func BenchmarkDecodeSnapshot(b *testing.B) {
	data, _ := EncodeSnapshot(sampleSnapshot())
	for b.Loop() {
		_, _ = DecodeSnapshot(data)
	}
}

func BenchmarkDescribe(b *testing.B) {
	m := sampleSnapshot().Metrics[0]
	for b.Loop() {
		_ = Describe(m)
	}
}

func BenchmarkFind(b *testing.B) {
	snap := sampleSnapshot()
	for b.Loop() {
		_, _ = snap.Find(KeyCPUBusyPercent)
	}
}

// The process table was added inside API v1, so it must round-trip and must
// not cost an older document its validity in either direction.
func TestTheProcessTableSurvivesTheRoundTrip(t *testing.T) {
	snap := sampleSnapshot()
	snap.Processes = []Process{{PID: 2, PPID: 1, Name: "qmcd", State: "R", MemoryBytes: 8 << 20, AliveSec: 90, FDs: 9}}
	data, err := EncodeSnapshot(snap)
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	back, err := DecodeSnapshot(data)
	if err != nil {
		t.Fatalf("decode: %v", err)
	}
	if len(back.Processes) != 1 || back.Processes[0] != snap.Processes[0] {
		t.Fatalf("the table came back wrong: %+v", back.Processes)
	}
}

func TestADaemonWithoutProcessesStillDecodes(t *testing.T) {
	data, err := EncodeSnapshot(sampleSnapshot())
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	if strings.Contains(string(data), "processes") {
		t.Fatalf("an empty table went on the wire: %s", data)
	}
	back, err := DecodeSnapshot([]byte(`{"api":1,"board":"b","metrics":[]}`))
	if err != nil || back.Processes != nil || back.ProcessesNote != "" {
		t.Fatalf("an older daemon's document: %+v (%v)", back, err)
	}
}
