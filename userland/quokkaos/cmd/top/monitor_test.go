package main

import (
	"errors"
	"strconv"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// fakeSampler returns its snapshots in turn, adding 0.5 s of cpu_ns to
// pid 7 at each.
type fakeSampler struct{ taken int }

func (f *fakeSampler) Take() stats.Snapshot {
	f.taken++
	cpu := uint64(f.taken) * 500_000_000
	return stats.Snapshot{
		UptimeSec: 6900, Load: "0.50 0.25 0.12 2/82 345",
		CPUs:   []stats.CPU{{Name: "cpu0", BusyPct: 12.5}},
		Memory: stats.Memory{TotalKB: 8388608, FreeKB: 8000000, CachedKB: 204800, DirtyKB: 1024},
		Processes: []stats.Process{
			{PID: "1", PPID: "0", UID: "0", Name: "init", MemoryBytes: "1048576", CPUNs: "0"},
			{PID: "7", PPID: "1", UID: "0", Name: "busy", MemoryBytes: "2048", CPUNs: itoa(cpu)},
		},
	}
}

func itoa(v uint64) string { return strconv.FormatUint(v, 10) }

type fakeFiles struct{ passwd string }

func (f fakeFiles) ReadFile(string) ([]byte, error) {
	if f.passwd == "" {
		return nil, errors.New("no passwd")
	}
	return []byte(f.passwd), nil
}

// fakeTerminal delivers keys typed in advance, then closes.
type fakeTerminal struct {
	keys     chan byte
	rows     int
	restored bool
}

func newFakeTerminal(rows int, typed string) *fakeTerminal {
	t := &fakeTerminal{keys: make(chan byte, len(typed)), rows: rows}
	for i := range len(typed) {
		t.keys <- typed[i]
	}
	close(t.keys)
	return t
}

func (f *fakeTerminal) Keys() <-chan byte { return f.keys }
func (f *fakeTerminal) Rows() int         { return f.rows }
func (f *fakeTerminal) Restore()          { f.restored = true }

// stepClock advances one second per reading.
func stepClock() func() time.Time {
	at := time.Date(2026, 12, 15, 14, 3, 12, 0, time.UTC)
	return func() time.Time {
		at = at.Add(time.Second)
		return at
	}
}

func TestBatchScreensShowHeaderAndBusiestFirst(t *testing.T) {
	var out strings.Builder
	opts := options{delay: time.Millisecond, iterations: 2, batch: true}
	newMonitor(&fakeSampler{}, fakeFiles{passwd: "root:x:0:0::/root:/bin/sh\n"}, newFakeTerminal(24, ""), &out, opts, stepClock()).Run()
	text := out.String()
	if strings.Contains(text, clearScreen) {
		t.Fatal("batch mode cleared the screen")
	}
	screens := strings.Split(text, "top - ")
	if len(screens) != 3 {
		t.Fatalf("%d screens:\n%s", len(screens)-1, text)
	}
	second := screens[2]
	for _, want := range []string{"up  1:55,  load average: 0.50, 0.25, 0.12", "Tasks:   2 total, threads 2 runnable of 82",
		"cpu0  12.5", "MiB Mem:    8192.0 total", "179.5 used,     200.0 cache,       1.0 dirty", columns} {
		if !strings.Contains(second, want) {
			t.Errorf("missing %q in:\n%s", want, second)
		}
	}
	table := second[strings.Index(second, columns)+len(columns)+1:]
	if !strings.HasPrefix(table, "    7     1 root      50.0") {
		t.Fatalf("busy process not first at 50%%:\n%s", table)
	}
}

func TestQuitsOnQ(t *testing.T) {
	var out strings.Builder
	term := newFakeTerminal(24, "xq")
	newMonitor(&fakeSampler{}, fakeFiles{}, term, &out, options{delay: time.Hour}, stepClock()).Run()
	if n := strings.Count(out.String(), "top - "); n != 1 {
		t.Fatalf("drew %d screens before q", n)
	}
	if !strings.Contains(out.String(), clearScreen) {
		t.Fatal("interactive screen not cleared")
	}
}

func TestEndOfInputDoesNotStopTop(t *testing.T) {
	var out strings.Builder
	opts := options{delay: time.Millisecond, iterations: 3}
	newMonitor(&fakeSampler{}, fakeFiles{}, newFakeTerminal(24, ""), &out, opts, stepClock()).Run()
	if n := strings.Count(out.String(), "top - "); n != 3 {
		t.Fatalf("drew %d screens, want 3", n)
	}
}

func TestInteractiveTableFitsTheWindow(t *testing.T) {
	sc := screen{header: []string{"a", "b"}, rows: []row{{pid: 1}, {pid: 2}, {pid: 3}}}
	got := render(sc, 6, true)
	if n := strings.Count(got, "\n"); n != 5 { // the last line stays free, or the window scrolls
		t.Fatalf("%d lines in a 6-line window, want 5:\n%s", n, got)
	}
	if strings.Count(render(sc, 6, false), "\n") != 8 { // 2 + blank + heading + 3 + blank
		t.Fatal("batch mode cut the table")
	}
}

func TestMissingPasswdShowsUIDs(t *testing.T) {
	m := newMonitor(&fakeSampler{}, fakeFiles{}, newFakeTerminal(24, ""), &strings.Builder{}, options{}, stepClock())
	rows := m.rowsOf((&fakeSampler{}).Take().Processes, time.Now())
	if rows[0].user != "0" {
		t.Fatalf("user %q", rows[0].user)
	}
}
