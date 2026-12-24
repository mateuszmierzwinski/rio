package main

import (
	"fmt"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// clearScreen homes the cursor and clears the window (ANSI).
const clearScreen = "\x1b[H\x1b[2J"

// columns is the process table's heading.
const columns = "  PID  PPID USER      %CPU   RES(MiB)     TIME+  COMMAND"

// headerLines are the summary lines above the table.
func headerLines(s stats.Snapshot, at time.Time) []string {
	load, _ := stats.ParseLoad(s.Load)
	lines := []string{
		"top -" + stats.UptimeLine(at, s.UptimeSec, load),
		fmt.Sprintf("Tasks: %3d total, threads %d runnable of %d", len(s.Processes), load.Running, load.Total),
		cpuLine(s.CPUs),
	}
	return append(lines, memoryLine(s.Memory))
}

// memoryLine says where the memory is: what programs and the kernel use, what
// the filesystem's cache holds (given back when a program wants it), and what
// waits to be written to a disk.
func memoryLine(m stats.Memory) string {
	used := m.TotalKB - min(m.FreeKB+m.CachedKB, m.TotalKB)
	return fmt.Sprintf("MiB Mem: %9s total, %9s free, %9s used, %9s cache, %9s dirty",
		mebibytes(m.TotalKB, 1024), mebibytes(m.FreeKB, 1024), mebibytes(used, 1024),
		mebibytes(m.CachedKB, 1024), mebibytes(m.DirtyKB, 1024))
}

// cpuLine is each hart's busy share since the last screen.
func cpuLine(cpus []stats.CPU) string {
	var b strings.Builder
	b.WriteString("%Cpu busy:")
	for _, c := range cpus {
		fmt.Fprintf(&b, "  %s %5.1f", c.Name, c.BusyPct)
	}
	return b.String()
}

// tableLine is one process.
func tableLine(r row) string {
	name := r.name
	return fmt.Sprintf("%5d %5d %-8.8s %5.1f %10s %9s  %s",
		r.pid, r.ppid, r.user, r.cpuPct, mebibytes(r.resBytes, 1), cpuTime(r.cpuNs), name)
}

// render is a whole screen: cleared first when interactive, and the table
// cut so the screen takes rows-1 lines — a newline on the last line would
// scroll the window — all of it in batch mode.
func render(sc screen, rows int, interactive bool) string {
	var b strings.Builder
	if interactive {
		b.WriteString(clearScreen)
	}
	for _, h := range sc.header {
		b.WriteString(h + "\n")
	}
	b.WriteString("\n" + columns + "\n")
	shown := sc.rows
	if room := rows - len(sc.header) - 3; interactive && room >= 0 && room < len(shown) {
		shown = shown[:room]
	}
	for _, r := range shown {
		b.WriteString(tableLine(r) + "\n")
	}
	if !interactive {
		b.WriteString("\n")
	}
	return b.String()
}
