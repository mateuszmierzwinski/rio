package console

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// boardProcesses is the live board's table: init and three services.
func boardProcesses() []proto.Process {
	return []proto.Process{
		{PID: 1, PPID: 0, Name: "init", State: "R", MemoryBytes: 8151040, AliveSec: 5892, FDs: 12},
		{PID: 2, PPID: 1, Name: "boardfsd", State: "R", MemoryBytes: 53133312, AliveSec: 5891, FDs: 9},
		{PID: 3, PPID: 1, Name: "statsd", State: "R", MemoryBytes: 69988352, AliveSec: 5890, FDs: 12},
		{PID: 4, PPID: 1, Name: "qmcd", State: "Z", MemoryBytes: 8204288, AliveSec: 5890, FDs: 10},
	}
}

func withProcesses() proto.Snapshot {
	snap := snapshot()
	snap.Processes = boardProcesses()
	return snap
}

func TestProcessLineLinesUpWithItsHeader(t *testing.T) {
	header, line := ProcessHeader(), ProcessLine(boardProcesses()[2])
	if len([]rune(header)) != len([]rune(line)) {
		t.Fatalf("columns do not line up:\n%s\n%s", header, line)
	}
	for _, want := range []string{"3", "1", "statsd", "R", "66.7 MiB", "1h38m10s", "12"} {
		if !strings.Contains(line, want) {
			t.Fatalf("the row has no %q: %q", want, line)
		}
	}
}

func TestProcessLineClipsALongName(t *testing.T) {
	line := ProcessLine(proto.Process{PID: 9, Name: strings.Repeat("x", 40)})
	if strings.Contains(line, strings.Repeat("x", nameWidth)) || !strings.Contains(line, "…") {
		t.Fatalf("a long name broke the columns: %q", line)
	}
}

func TestAlive(t *testing.T) {
	for sec, want := range map[uint64]string{0: "0s", 59: "59s", 5892: "1h38m12s"} {
		if got := Alive(sec); got != want {
			t.Fatalf("Alive(%d) = %q, want %q", sec, got, want)
		}
	}
	if got := Alive(^uint64(0)); strings.HasPrefix(got, "-") {
		t.Fatalf("a nonsense alive time overflowed: %q", got)
	}
}

func TestProcessesAbsenceAndTitle(t *testing.T) {
	cases := []struct {
		snap       proto.Snapshot
		title, why string
	}{
		{withProcesses(), "Processes (4)", ""},
		{proto.Snapshot{}, "Processes", "not reported by this daemon"},
		{proto.Snapshot{ProcessesNote: "/proc/ps/by-pid: gone"}, "Processes", "unavailable (/proc/ps/by-pid: gone)"},
		{proto.Snapshot{Processes: []proto.Process{}}, "Processes (0)", "the board lists no processes"},
	}
	for _, c := range cases {
		if got := ProcessesTitle(c.snap); got != c.title {
			t.Fatalf("title = %q, want %q", got, c.title)
		}
		if got := ProcessesAbsence(c.snap); got != c.why {
			t.Fatalf("absence = %q, want %q", got, c.why)
		}
	}
}

func TestReportShowsTheProcessTable(t *testing.T) {
	out := new(strings.Builder)
	if err := Report(out, "192.168.86.247:9910", withProcesses()); err != nil {
		t.Fatalf("Report: %v", err)
	}
	text := out.String()
	for _, want := range []string{"Processes (4)", ProcessHeader(), "boardfsd", "statsd", "qmcd", "50.7 MiB"} {
		if !strings.Contains(text, want) {
			t.Fatalf("the report has no %q:\n%s", want, text)
		}
	}
	if strings.Index(text, "init") > strings.Index(text, "qmcd") {
		t.Fatalf("the table is not in pid order:\n%s", text)
	}
}

func TestReportSaysWhyThereIsNoTable(t *testing.T) {
	out := new(strings.Builder)
	snap := snapshot()
	snap.ProcessesNote = "/proc/ps/by-pid: open /proc/ps/by-pid: no such file or directory"
	if err := Report(out, "board:9910", snap); err != nil {
		t.Fatalf("Report: %v", err)
	}
	if !strings.Contains(out.String(), "unavailable (/proc/ps/by-pid") {
		t.Fatalf("a missing table was not explained:\n%s", out.String())
	}
}

func TestTheWindowDrawsTheProcessTable(t *testing.T) {
	h := newHarness(t, func(int) (proto.Snapshot, error) { return withProcesses(), nil })
	screen := h.text(t)
	for _, want := range []string{"Processes (4)", "PID", "NAME", "init", "boardfsd", "statsd", "qmcd"} {
		if !strings.Contains(screen, want) {
			t.Fatalf("the screen has no %q:\n%s", want, screen)
		}
	}
}

func TestTheWindowSaysWhenTheDaemonSendsNoTable(t *testing.T) {
	h := newHarness(t, answering)
	if screen := h.text(t); !strings.Contains(screen, "not reported by this daemon") {
		t.Fatalf("an older daemon's missing table was not explained:\n%s", screen)
	}
}

func TestAShortWindowCountsTheProcessesItCannotShow(t *testing.T) {
	h := newHarness(t, func(int) (proto.Snapshot, error) { return withProcesses(), nil })
	h.terminal.h = 16
	h.console.Handle(term.Event{Kind: term.EvResize, X: 100, Y: 16})
	screen := h.text(t)
	if !strings.Contains(screen, "… 3 more — enlarge the window") || !strings.Contains(screen, "init") {
		t.Fatalf("hidden processes were cut off silently:\n%s", screen)
	}
}

func BenchmarkProcessLine(b *testing.B) {
	p := boardProcesses()[2]
	for b.Loop() {
		_ = ProcessLine(p)
	}
}

func BenchmarkProcessHeader(b *testing.B) {
	for b.Loop() {
		_ = ProcessHeader()
	}
}

func BenchmarkAlive(b *testing.B) {
	for b.Loop() {
		_ = Alive(5892)
	}
}

func BenchmarkProcessesAbsence(b *testing.B) {
	snap := withProcesses()
	for b.Loop() {
		_ = ProcessesAbsence(snap)
	}
}

func BenchmarkProcessesTitle(b *testing.B) {
	snap := withProcesses()
	for b.Loop() {
		_ = ProcessesTitle(snap)
	}
}
