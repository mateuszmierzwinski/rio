package procsource

import (
	"errors"
	"strings"
	"testing"
)

func TestKeyValues(t *testing.T) {
	fields := keyValues("a: 1\n  b :  two  \nnot a field\n\nc:\n")
	if fields["a"] != "1" || fields["b"] != "two" || fields["c"] != "" {
		t.Fatalf("fields = %+v", fields)
	}
	if _, ok := fields["not a field"]; ok {
		t.Fatal("a line with no colon became a field")
	}
	if len(fields) != 3 {
		t.Fatalf("want three fields, got %+v", fields)
	}
}

func TestKeyValuesKeepsTheFirstOfADuplicate(t *testing.T) {
	if fields := keyValues("a: 1\na: 2\n"); fields["a"] != "1" {
		t.Fatalf("a contradicting file resolved to %q", fields["a"])
	}
}

func TestKeyValuesOfNothing(t *testing.T) {
	if fields := keyValues(""); len(fields) != 0 {
		t.Fatalf("fields = %+v", fields)
	}
}

func TestNumber(t *testing.T) {
	for _, text := range []string{"42", " 42 ", "42.5", "-1", "0"} {
		if _, err := number(text); err != nil {
			t.Fatalf("number(%q): %v", text, err)
		}
	}
	for _, text := range []string{"", "unreadable", "4 2", "0x10", "two"} {
		if _, err := number(text); !errors.Is(err, ErrNotANumber) {
			t.Fatalf("number(%q) err = %v, want ErrNotANumber", text, err)
		}
	}
}

// The error has to name what it saw: a parser that only said "invalid
// syntax" would leave the next reader bisecting a file.
func TestNumberNamesWhatItSaw(t *testing.T) {
	_, err := number("unreadable")
	if !strings.Contains(err.Error(), "unreadable") {
		t.Fatalf("err = %v", err)
	}
}

func TestNumberClipsALongValueOutOfItsError(t *testing.T) {
	_, err := number(strings.Repeat("z", maxQuoted*4))
	// The reason, the quoted value cut to the bound, and the quotes and
	// ellipsis around it — and nothing like the kilobyte it was given.
	if room := len(ErrNotANumber.Error()) + maxQuoted + 8; len(err.Error()) > room {
		t.Fatalf("the error is %d bytes long, want at most %d", len(err.Error()), room)
	}
	if !strings.Contains(err.Error(), "…") {
		t.Fatalf("a clipped value is not marked as clipped: %v", err)
	}
}

func TestKilobytes(t *testing.T) {
	fields := map[string]string{"MemTotal": "1024 kB", "Plain": "2048", "Odd": "3 kB "}
	for name, want := range map[string]float64{"MemTotal": 1024 * 1024, "Plain": 2048 * 1024, "Odd": 3 * 1024} {
		got, err := kilobytes(fields, name)
		if err != nil || got != want {
			t.Fatalf("kilobytes(%s) = %v, %v; want %v", name, got, err, want)
		}
	}
}

func TestKilobytesRefusals(t *testing.T) {
	fields := map[string]string{"Bad": "lots kB"}
	if _, err := kilobytes(fields, "Missing"); !errors.Is(err, ErrNoField) {
		t.Fatalf("err = %v, want ErrNoField", err)
	}
	if _, err := kilobytes(fields, "Bad"); !errors.Is(err, ErrNotANumber) {
		t.Fatalf("err = %v, want ErrNotANumber", err)
	}
}

func TestParseCPUTimes(t *testing.T) {
	// user 100, nice 0, system 100, idle 800, iowait 50: 200 busy of 1050.
	times, err := parseCPUTimes("cpu  100 0 100 800 50\n")
	if err != nil {
		t.Fatalf("parseCPUTimes: %v", err)
	}
	if times.busy != 200 || times.total != 1050 {
		t.Fatalf("times = %+v, want busy 200 of 1050", times)
	}
}

// A processor waiting for a disk is not doing work: counting iowait as
// busy is how a storage stall is reported as a CPU problem.
func TestParseCPUTimesCountsIowaitAsIdling(t *testing.T) {
	times, err := parseCPUTimes("cpu 0 0 0 0 999\n")
	if err != nil {
		t.Fatalf("parseCPUTimes: %v", err)
	}
	if times.busy != 0 || times.total != 999 {
		t.Fatalf("times = %+v, want nothing busy", times)
	}
}

func TestParseCPUTimesIgnoresPerProcessorLines(t *testing.T) {
	times, err := parseCPUTimes("intr 1 2 3\ncpu0 9 9 9 9 9\ncpu 1 1 1 1 1\n")
	if err != nil {
		t.Fatalf("parseCPUTimes: %v", err)
	}
	if times.total != 5 {
		t.Fatalf("times = %+v, want the aggregate line only", times)
	}
}

func TestCPUFieldsRefusals(t *testing.T) {
	for _, text := range []string{"", "cpu0 1 2 3 4 5\n", "cpu 1 2 3\n", "cpu\n"} {
		if _, err := cpuFields(text); !errors.Is(err, ErrNoCPULine) {
			t.Fatalf("cpuFields(%q) err = %v, want ErrNoCPULine", text, err)
		}
	}
}

func TestNumbers(t *testing.T) {
	got, err := numbers([]string{"1", "2", "3"})
	if err != nil || len(got) != 3 || got[2] != 3 {
		t.Fatalf("numbers = %v, %v", got, err)
	}
	if _, err := numbers([]string{"1", "x"}); !errors.Is(err, ErrNotANumber) {
		t.Fatalf("err = %v, want ErrNotANumber", err)
	}
}

func TestClip(t *testing.T) {
	if got := clip("short"); got != "short" {
		t.Fatalf("clip = %q", got)
	}
	long := clip(strings.Repeat("a", maxQuoted+10))
	if len(long) != maxQuoted+len("…") {
		t.Fatalf("clip kept %d bytes", len(long))
	}
}

func BenchmarkKeyValues(b *testing.B) {
	for b.Loop() {
		_ = keyValues(boardThermal)
	}
}

func BenchmarkNumber(b *testing.B) {
	for b.Loop() {
		_, _ = number("38299")
	}
}

func BenchmarkKilobytes(b *testing.B) {
	fields := keyValues(linuxMeminfo)
	for b.Loop() {
		_, _ = kilobytes(fields, fieldMemTotal)
	}
}

func BenchmarkParseCPUTimes(b *testing.B) {
	for b.Loop() {
		_, _ = parseCPUTimes(statFirst)
	}
}

func BenchmarkCPUFields(b *testing.B) {
	for b.Loop() {
		_, _ = cpuFields(statFirst)
	}
}

func BenchmarkNumbers(b *testing.B) {
	fields := []string{"100", "0", "100", "800", "0"}
	for b.Loop() {
		_, _ = numbers(fields)
	}
}

func BenchmarkClip(b *testing.B) {
	for b.Loop() {
		_ = clip("unreadable")
	}
}

func TestCount(t *testing.T) {
	for text, want := range map[string]uint64{"0": 0, "42\n": 42, " 8151040 ": 8151040} {
		if got, err := count(text); err != nil || got != want {
			t.Fatalf("count(%q) = %v, %v; want %v", text, got, err, want)
		}
	}
	for _, text := range []string{"", "-1", "4.2", "self", "1 2"} {
		if _, err := count(text); !errors.Is(err, ErrNotANumber) {
			t.Fatalf("count(%q) err = %v, want ErrNotANumber", text, err)
		}
	}
}

func TestFirstLine(t *testing.T) {
	for text, want := range map[string]string{"init\n": "init", "  a b \nc\n": "a b", "": "", "\nlater": ""} {
		if got := firstLine(text); got != want {
			t.Fatalf("firstLine(%q) = %q, want %q", text, got, want)
		}
	}
}

func TestProcessName(t *testing.T) {
	if got := processName("statsd"); got != "statsd" {
		t.Fatalf("a plain name changed: %q", got)
	}
	if got := processName("a\tb\x07c‮"); got != "a?b?c‮" {
		t.Fatalf("control characters survived: %q", got)
	}
	long := processName(strings.Repeat("n", maxName*2))
	if len([]rune(long)) != maxName+1 || !strings.HasSuffix(long, "…") {
		t.Fatalf("a long name was not bounded: %d runes", len([]rune(long)))
	}
}

func BenchmarkCount(b *testing.B) {
	for b.Loop() {
		_, _ = count("8151040\n")
	}
}

func BenchmarkFirstLine(b *testing.B) {
	for b.Loop() {
		_ = firstLine("statsd\n")
	}
}

func BenchmarkProcessName(b *testing.B) {
	for b.Loop() {
		_ = processName("statsd")
	}
}
