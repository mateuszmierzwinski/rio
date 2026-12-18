package main

import (
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

func TestUserNamesMapsUIDsAndSkipsJunk(t *testing.T) {
	got := userNames("root:x:0:0::/root:/bin/sh\nbad line\n:x:5:5\nmatt:x:1000:1000::/home/matt:/bin/sh\n")
	if got["0"] != "root" || got["1000"] != "matt" || len(got) != 2 {
		t.Fatalf("userNames = %v", got)
	}
}

func TestCPUPercentIsAShareOfOneHart(t *testing.T) {
	if got := cpuPercent(0, 500_000_000, true, time.Second); got != 50 {
		t.Fatalf("half a second in one = %v", got)
	}
	if got := cpuPercent(0, 2_000_000_000, true, time.Second); got != 200 {
		t.Fatalf("two harts flat out = %v", got)
	}
}

func TestCPUPercentIsZeroWithoutAComparison(t *testing.T) {
	cases := []struct {
		prev, now uint64
		seen      bool
		elapsed   time.Duration
	}{
		{0, 100, false, time.Second},  // first screen
		{500, 100, true, time.Second}, // pid reused
		{0, 100, true, 0},             // no time passed
	}
	for _, c := range cases {
		if got := cpuPercent(c.prev, c.now, c.seen, c.elapsed); got != 0 {
			t.Errorf("cpuPercent(%+v) = %v", c, got)
		}
	}
}

func TestNumberIsZeroForWhatIsNotOne(t *testing.T) {
	if number(" 42\n") != 42 || number("") != 0 || number("?") != 0 {
		t.Fatal("number")
	}
}

func TestToRowFallsBackToTheUIDAndComputesCPU(t *testing.T) {
	p := stats.Process{PID: "7", PPID: "1", UID: "33", Name: "qmcd", MemoryBytes: "1048576", CPUNs: "300000000"}
	r := toRow(p, map[string]string{"0": "root"}, map[string]uint64{"7": 100_000_000}, time.Second)
	if r.pid != 7 || r.ppid != 1 || r.user != "33" || r.cpuPct != 20 || r.resBytes != 1<<20 || r.name != "qmcd" {
		t.Fatalf("toRow = %+v", r)
	}
}

func TestSortRowsBusiestThenLargestThenPID(t *testing.T) {
	rows := []row{{pid: 3}, {pid: 2, resBytes: 10}, {pid: 9, cpuPct: 1}, {pid: 1}}
	sortRows(rows)
	order := [4]int{rows[0].pid, rows[1].pid, rows[2].pid, rows[3].pid}
	if order != [4]int{9, 2, 1, 3} {
		t.Fatalf("order %v", order)
	}
}

func TestCPUTimeIsMinutesSecondsHundredths(t *testing.T) {
	if got := cpuTime(61_230_000_000); got != "1:01.23" {
		t.Fatalf("cpuTime = %q", got)
	}
	if got := cpuTime(0); got != "0:00.00" {
		t.Fatalf("cpuTime(0) = %q", got)
	}
}

func TestMebibytes(t *testing.T) {
	if mebibytes(8388608, 1024) != "8192.0" || mebibytes(1<<19, 1) != "0.5" {
		t.Fatal("mebibytes")
	}
}

func BenchmarkUserNames(b *testing.B) {
	for b.Loop() {
		userNames("root:x:0:0::/root:/bin/sh\nmatt:x:1000:1000::/home/matt:/bin/sh\n")
	}
}

func BenchmarkCPUPercent(b *testing.B) {
	for b.Loop() {
		cpuPercent(1, 500_000_000, true, time.Second)
	}
}

func BenchmarkNumber(b *testing.B) {
	for b.Loop() {
		number("123456789\n")
	}
}

func BenchmarkToRow(b *testing.B) {
	p := stats.Process{PID: "7", PPID: "1", UID: "0", Name: "qmcd", MemoryBytes: "1048576", CPUNs: "300000000"}
	names, prev := map[string]string{"0": "root"}, map[string]uint64{"7": 1}
	for b.Loop() {
		toRow(p, names, prev, time.Second)
	}
}

func BenchmarkSortRows(b *testing.B) {
	for b.Loop() {
		sortRows([]row{{pid: 3}, {pid: 2, resBytes: 10}, {pid: 9, cpuPct: 1}, {pid: 1}})
	}
}

func BenchmarkCPUTime(b *testing.B) {
	for b.Loop() {
		cpuTime(61_230_000_000)
	}
}

func BenchmarkMebibytes(b *testing.B) {
	for b.Loop() {
		mebibytes(8388608, 1024)
	}
}
