package console

import (
	"errors"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

func TestSectionsGroupsAndOrdersTheMetrics(t *testing.T) {
	out := Sections(snapshot())
	if len(out) != 2 {
		t.Fatalf("want the two sections the snapshot has metrics for, got %+v", titles(out))
	}
	// The machine's figures come before the daemon's own, whatever order
	// the daemon wired its sources in.
	if out[0].Title != "Processors" || out[1].Title != "Temperature" {
		t.Fatalf("sections = %v", titles(out))
	}
	if len(out[0].Metrics) != 2 || out[0].Metrics[0].Key != proto.KeyCPUCount {
		t.Fatalf("the processor section is wrong: %+v", out[0].Metrics)
	}
}

// A daemon newer than the console still shows everything it sends: the
// metric list is a list, and dropping what the console has not heard of
// would hide a board's new figures behind a console upgrade.
func TestSectionsKeepsAMetricItHasNeverHeardOf(t *testing.T) {
	snap := snapshot()
	snap.Metrics = append(snap.Metrics, proto.Metric{
		Key: "tasks.running", Label: "Tasks running", Unit: proto.UnitCount,
		Scope: proto.ScopeSystem, Source: "/proc/tasks", Available: true, Value: 12,
	})
	out := Sections(snap)
	last := out[len(out)-1]
	if last.Title != "Other" || len(last.Metrics) != 1 || last.Metrics[0].Key != "tasks.running" {
		t.Fatalf("an unknown metric was dropped: %+v", titles(out))
	}
}

func TestSectionsOfAnEmptySnapshot(t *testing.T) {
	if out := Sections(proto.Snapshot{}); len(out) != 0 {
		t.Fatalf("want no sections, got %v", titles(out))
	}
}

func titles(sections []Section) []string {
	out := make([]string, 0, len(sections))
	for _, s := range sections {
		out = append(out, s.Title)
	}
	return out
}

func TestBackoff(t *testing.T) {
	policy := Retry{First: time.Second, Max: 16 * time.Second}
	cases := map[int]time.Duration{
		0: time.Second, 1: time.Second, 2: 2 * time.Second, 3: 4 * time.Second,
		4: 8 * time.Second, 5: 16 * time.Second, 6: 16 * time.Second, 1000: 16 * time.Second,
	}
	for fails, want := range cases {
		if got := Backoff(fails, policy); got != want {
			t.Fatalf("Backoff(%d) = %v, want %v", fails, got, want)
		}
	}
}

// A policy that makes no sense must still produce a wait: a console that
// divided by zero or waited forever would be worse than one that picks a
// second.
func TestBackoffOfANonsensePolicy(t *testing.T) {
	cases := []Retry{{}, {First: -time.Second, Max: -time.Second}, {First: 10 * time.Second, Max: time.Second}}
	for _, policy := range cases {
		for _, fails := range []int{0, 1, 5, 100} {
			if got := Backoff(fails, policy); got <= 0 {
				t.Fatalf("Backoff(%d, %+v) = %v", fails, policy, got)
			}
		}
	}
}

func TestShortAndAge(t *testing.T) {
	now := time.Date(2026, 10, 24, 12, 0, 0, 0, time.UTC)
	cases := []struct {
		d          time.Duration
		short, age string
	}{
		{0, "now", "just now"},
		{100 * time.Millisecond, "1s", "just now"},
		{time.Second, "1s", "1s ago"},
		{90 * time.Second, "1m30s", "1m30s ago"},
		{time.Hour, "1h0m0s", "1h0m0s ago"},
		{-time.Second, "now", "just now"},
	}
	for _, c := range cases {
		if got := Short(c.d); got != c.short {
			t.Fatalf("Short(%v) = %q, want %q", c.d, got, c.short)
		}
		if got := Age(now, now.Add(-c.d)); got != c.age {
			t.Fatalf("Age(-%v) = %q, want %q", c.d, got, c.age)
		}
	}
}

func TestFormatValue(t *testing.T) {
	cases := []struct {
		name string
		m    proto.Metric
		want string
	}{
		{"a temperature", proto.Metric{Unit: proto.UnitCelsius, Available: true, Value: 38.299}, "38.3 °C"},
		{"a percentage", proto.Metric{Unit: proto.UnitPercent, Available: true, Value: 50}, "50.0 %"},
		{"bytes", proto.Metric{Unit: proto.UnitBytes, Available: true, Value: 2048}, "2.0 KiB"},
		{"a count", proto.Metric{Unit: proto.UnitCount, Available: true, Value: 4}, "4"},
		{"a unit the console has not met", proto.Metric{Unit: "volts", Available: true, Value: 3.3}, "3.3 volts"},
		{"nothing to show", proto.Metric{Unit: proto.UnitPercent, Value: 99}, "n/a"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			if got := FormatValue(c.m); got != c.want {
				t.Fatalf("FormatValue = %q, want %q", got, c.want)
			}
		})
	}
}

// The value an unavailable metric carries is padding, not a measurement,
// so it must never be drawn whatever it holds.
func TestFormatValueNeverShowsAnUnavailableNumber(t *testing.T) {
	for _, unit := range []string{proto.UnitPercent, proto.UnitBytes, proto.UnitCelsius, proto.UnitCount, ""} {
		got := FormatValue(proto.Metric{Unit: unit, Value: 12345})
		if got != "n/a" {
			t.Fatalf("an unavailable %s metric drew %q", unit, got)
		}
	}
}

func TestHumanBytes(t *testing.T) {
	cases := map[float64]string{
		0: "0 B", 512: "512 B", 1024: "1.0 KiB", 1536: "1.5 KiB",
		1 << 20: "1.0 MiB", 8 << 30: "8.0 GiB", 1 << 50: "1.0 PiB",
		1 << 60: "1024.0 PiB", -1: "n/a",
	}
	for value, want := range cases {
		if got := HumanBytes(value); got != want {
			t.Fatalf("HumanBytes(%v) = %q, want %q", value, got, want)
		}
	}
}

func TestBar(t *testing.T) {
	cases := []struct {
		width   int
		percent float64
		want    string
	}{
		{12, 0, "[░░░░░░░░░░]"},
		{12, 100, "[██████████]"},
		{12, 50, "[█████░░░░░]"},
		{12, 150, "[██████████]"},
		{12, -10, "[░░░░░░░░░░]"},
		{3, 50, ""},
		{0, 50, ""},
	}
	for _, c := range cases {
		got := Bar(c.width, c.percent)
		if got != c.want {
			t.Fatalf("Bar(%d, %v) = %q, want %q", c.width, c.percent, got, c.want)
		}
		if c.want != "" && len([]rune(got)) != c.width {
			t.Fatalf("Bar(%d, %v) is %d cells wide", c.width, c.percent, len([]rune(got)))
		}
	}
}

func TestOneLine(t *testing.T) {
	if got := oneLine("a\nb\tc\n"); got != "a; b c" {
		t.Fatalf("oneLine = %q", got)
	}
	long := oneLine(strings.Repeat("x", maxMessage*2))
	if len([]rune(long)) != maxMessage+1 {
		t.Fatalf("oneLine kept %d runes", len([]rune(long)))
	}
	if got := oneLine(""); got != "" {
		t.Fatalf("oneLine(\"\") = %q", got)
	}
}

func TestTailText(t *testing.T) {
	missing := proto.Metric{Source: "/proc/stat", Note: "no such file"}
	if got := tailText(missing); got != "/proc/stat: no such file" {
		t.Fatalf("tailText = %q", got)
	}
	noted := proto.Metric{Source: "/proc/thermal", Available: true, Note: "sensor x"}
	if got := tailText(noted); got != "sensor x" {
		t.Fatalf("tailText = %q", got)
	}
	plain := proto.Metric{Source: "go runtime", Available: true}
	if got := tailText(plain); got != "go runtime" {
		t.Fatalf("tailText = %q", got)
	}
}

func TestReportShowsBothWhatIsThereAndWhatIsNot(t *testing.T) {
	out := new(strings.Builder)
	if err := Report(out, "192.168.86.247:9910", snapshot()); err != nil {
		t.Fatalf("Report: %v", err)
	}
	text := out.String()
	for _, want := range []string{
		"192.168.86.247:9910", "visionfive2", "daemon up 1m30s",
		"Die temperature", "38.3 °C", "Processors busy", "n/a", "no such file",
	} {
		if !strings.Contains(text, want) {
			t.Fatalf("the report has no %q:\n%s", want, text)
		}
	}
}

func TestReportOfASnapshotWithNothingInIt(t *testing.T) {
	out := new(strings.Builder)
	if err := Report(out, "board:9910", proto.Snapshot{API: proto.Version}); err != nil {
		t.Fatalf("Report: %v", err)
	}
	if !strings.Contains(out.String(), "—") {
		t.Fatalf("a nameless board was not reported as one:\n%s", out.String())
	}
}

func TestReportReportsAWriteThatFailed(t *testing.T) {
	if err := Report(brokenWriter{}, "board:9910", snapshot()); err == nil {
		t.Fatal("a failed write was reported as success")
	}
}

// brokenWriter fails every write: a pipe whose reader has gone.
type brokenWriter struct{}

func (brokenWriter) Write([]byte) (int, error) { return 0, errors.New("the writer is gone") }

func BenchmarkSections(b *testing.B) {
	snap := snapshot()
	for b.Loop() {
		_ = Sections(snap)
	}
}

func BenchmarkBackoff(b *testing.B) {
	policy := Retry{First: time.Second, Max: 16 * time.Second}
	for b.Loop() {
		_ = Backoff(5, policy)
	}
}

func BenchmarkShort(b *testing.B) {
	for b.Loop() {
		_ = Short(90 * time.Second)
	}
}

func BenchmarkAge(b *testing.B) {
	now := time.Now()
	then := now.Add(-5 * time.Second)
	for b.Loop() {
		_ = Age(now, then)
	}
}

func BenchmarkFormatValue(b *testing.B) {
	m := proto.Metric{Unit: proto.UnitCelsius, Available: true, Value: 38.299}
	for b.Loop() {
		_ = FormatValue(m)
	}
}

func BenchmarkHumanBytes(b *testing.B) {
	for b.Loop() {
		_ = HumanBytes(8 << 30)
	}
}

func BenchmarkBar(b *testing.B) {
	for b.Loop() {
		_ = Bar(22, 37.5)
	}
}

func BenchmarkOneLine(b *testing.B) {
	text := "dial tcp 192.168.86.247:9910: connect: connection refused"
	for b.Loop() {
		_ = oneLine(text)
	}
}

func BenchmarkTailText(b *testing.B) {
	m := proto.Metric{Source: "/proc/stat", Note: "no such file"}
	for b.Loop() {
		_ = tailText(m)
	}
}

func BenchmarkReport(b *testing.B) {
	snap := snapshot()
	out := new(strings.Builder)
	for b.Loop() {
		out.Reset()
		_ = Report(out, "board:9910", snap)
	}
}

// ui.Clip keeps the end of a text; this keeps the beginning, and the
// outage line needs the beginning — the word "UNREACHABLE" is the whole
// message on a narrow terminal.
func TestClipHead(t *testing.T) {
	cases := []struct {
		text  string
		width int
		want  string
	}{
		{"UNREACHABLE: connection refused", 31, "UNREACHABLE: connection refused"},
		{"UNREACHABLE: connection refused", 15, "UNREACHABLE: c…"},
		{"UNREACHABLE", 1, "U"},
		{"UNREACHABLE", 0, ""},
		{"", 10, ""},
	}
	for _, c := range cases {
		got := ClipHead(c.text, c.width)
		if got != c.want {
			t.Fatalf("ClipHead(%q, %d) = %q, want %q", c.text, c.width, got, c.want)
		}
		if len([]rune(got)) > c.width {
			t.Fatalf("ClipHead(%q, %d) is %d runes", c.text, c.width, len([]rune(got)))
		}
	}
}

func BenchmarkClipHead(b *testing.B) {
	text := "UNREACHABLE: dial tcp 192.168.86.247:9910: connect: connection refused"
	for b.Loop() {
		_ = ClipHead(text, 60)
	}
}
