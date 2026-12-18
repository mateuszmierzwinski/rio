package main

import (
	"fmt"
	"sort"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// userNames maps uid to login name from /etc/passwd text.
func userNames(passwd string) map[string]string {
	names := map[string]string{}
	for _, line := range strings.Split(passwd, "\n") {
		f := strings.Split(line, ":")
		if len(f) >= 3 && f[0] != "" {
			names[f[2]] = f[0]
		}
	}
	return names
}

// cpuPercent is the share of one hart a process used between two readings
// of its cpu_ns: 100 is one hart flat out. 0 for the first reading, a
// reused pid (time went backwards) or no time passed.
func cpuPercent(prevNs, nowNs uint64, seen bool, elapsed time.Duration) float64 {
	if !seen || nowNs < prevNs || elapsed <= 0 {
		return 0
	}
	return 100 * float64(nowNs-prevNs) / float64(elapsed.Nanoseconds())
}

// number is a /proc value as an integer, 0 when it is not one.
func number(s string) uint64 {
	v, _ := strconv.ParseUint(strings.TrimSpace(s), 10, 64)
	return v
}

// toRow turns one process reading into a row; prev holds the cpu_ns each
// pid had at the last screen.
func toRow(p stats.Process, names map[string]string, prev map[string]uint64, elapsed time.Duration) row {
	cpu := number(p.CPUNs)
	before, seen := prev[p.PID]
	user := names[p.UID]
	if user == "" {
		user = p.UID
	}
	return row{
		pid: int(number(p.PID)), ppid: int(number(p.PPID)), user: user, // #nosec G115 -- pids are small
		cpuPct: cpuPercent(before, cpu, seen, elapsed), resBytes: number(p.MemoryBytes), cpuNs: cpu, name: p.Name,
	}
}

// sortRows orders busiest first, then largest, then by pid.
func sortRows(rows []row) {
	sort.SliceStable(rows, func(i, j int) bool {
		a, b := rows[i], rows[j]
		if a.cpuPct != b.cpuPct {
			return a.cpuPct > b.cpuPct
		}
		if a.resBytes != b.resBytes {
			return a.resBytes > b.resBytes
		}
		return a.pid < b.pid
	})
}

// cpuTime is accumulated time as top's TIME+: minutes:seconds.hundredths.
func cpuTime(ns uint64) string {
	hundredths := ns / 10_000_000
	return fmt.Sprintf("%d:%02d.%02d", hundredths/6000, hundredths/100%60, hundredths%100)
}

// mebibytes is a byte or kibibyte count in MiB to one decimal.
func mebibytes(v uint64, unit uint64) string {
	return strconv.FormatFloat(float64(v*unit)/(1<<20), 'f', 1, 64)
}
