package metrics

import "testing"

// descriptors is a pair of declarations the transforms are exercised
// against.
func descriptors() []Descriptor {
	return []Descriptor{
		{Key: "a", Label: "A", Unit: UnitCount, Scope: ScopeSystem},
		{Key: "b", Label: "B", Unit: UnitPercent, Scope: ScopeDaemon},
	}
}

func TestJoinPairsDeclarationsWithSamples(t *testing.T) {
	src := &fakeSource{name: "s", declares: descriptors()}
	out := join(src, []Sample{{Key: "b", Value: 50, Note: "n"}})
	if len(out) != 2 {
		t.Fatalf("want two readings, got %d", len(out))
	}
	if out[0].Available || out[0].Key != "a" {
		t.Fatalf("the unanswered metric is wrong: %+v", out[0])
	}
	if !out[1].Available || out[1].Value != 50 || out[1].Note != "n" || out[1].Scope != ScopeDaemon {
		t.Fatalf("the answered metric is wrong: %+v", out[1])
	}
}

func TestJoinOfASourceThatDeclaresNothingIsEmpty(t *testing.T) {
	src := &fakeSource{name: "s"}
	if out := join(src, []Sample{{Key: "a", Value: 1}}); len(out) != 0 {
		t.Fatalf("want nothing, got %+v", out)
	}
}

func TestAllUnavailableKeepsEveryDeclaration(t *testing.T) {
	src := &fakeSource{name: "/proc/meminfo", declares: descriptors()}
	out := allUnavailable(src, "open: no such file")
	if len(out) != 2 {
		t.Fatalf("want two readings, got %d", len(out))
	}
	for _, r := range out {
		if r.Available || r.Note != "open: no such file" || r.Source != "/proc/meminfo" {
			t.Fatalf("a reading is wrong: %+v", r)
		}
	}
}

func TestSamplesByKeyKeepsTheFirstOfADuplicate(t *testing.T) {
	have := samplesByKey([]Sample{{Key: "a", Value: 1}, {Key: "a", Value: 2}})
	if len(have) != 1 || have["a"].Value != 1 {
		t.Fatalf("a contradicting source was resolved to the later value: %+v", have)
	}
}

func TestSamplesByKeyOfNothing(t *testing.T) {
	if have := samplesByKey(nil); len(have) != 0 {
		t.Fatalf("want an empty index, got %+v", have)
	}
}

func TestAvailableAndUnavailableCarryTheDescriptor(t *testing.T) {
	d := descriptors()[0]
	got := available(d, "src", Sample{Key: "a", Value: 3, Note: "note"})
	if !got.Available || got.Value != 3 || got.Label != "A" || got.Note != "note" {
		t.Fatalf("available is wrong: %+v", got)
	}
	missing := unavailable(d, "src", "because")
	if missing.Available || missing.Value != 0 || missing.Note != "because" || missing.Unit != UnitCount {
		t.Fatalf("unavailable is wrong: %+v", missing)
	}
}

func TestPercent(t *testing.T) {
	cases := []struct {
		name       string
		part, all  float64
		want       float64
		wantAnswer bool
	}{
		{"half", 50, 100, 50, true},
		{"none used", 0, 100, 0, true},
		{"over the whole is capped", 150, 100, 100, true},
		{"a whole of zero has no answer", 1, 0, 0, false},
		{"a negative whole has no answer", 1, -5, 0, false},
		{"a negative part has no answer", -1, 100, 0, false},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			got, ok := Percent(c.part, c.all)
			if got != c.want || ok != c.wantAnswer {
				t.Fatalf("Percent(%v,%v) = %v,%v want %v,%v", c.part, c.all, got, ok, c.want, c.wantAnswer)
			}
		})
	}
}

func BenchmarkJoin(b *testing.B) {
	src := &fakeSource{name: "s", declares: descriptors()}
	samples := []Sample{{Key: "a", Value: 1}, {Key: "b", Value: 2}}
	for b.Loop() {
		_ = join(src, samples)
	}
}

func BenchmarkAllUnavailable(b *testing.B) {
	src := &fakeSource{name: "s", declares: descriptors()}
	for b.Loop() {
		_ = allUnavailable(src, "gone")
	}
}

func BenchmarkSamplesByKey(b *testing.B) {
	samples := []Sample{{Key: "a", Value: 1}, {Key: "b", Value: 2}}
	for b.Loop() {
		_ = samplesByKey(samples)
	}
}

func BenchmarkAvailable(b *testing.B) {
	d, s := descriptors()[0], Sample{Key: "a", Value: 1}
	for b.Loop() {
		_ = available(d, "src", s)
	}
}

func BenchmarkUnavailable(b *testing.B) {
	d := descriptors()[0]
	for b.Loop() {
		_ = unavailable(d, "src", "gone")
	}
}

func BenchmarkPercent(b *testing.B) {
	for b.Loop() {
		_, _ = Percent(37, 100)
	}
}
