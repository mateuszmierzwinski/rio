// Package stats turns the kernel's /proc and /sys files into a Snapshot.
// It knows the file formats and nothing about HTTP.
package stats

import (
	"strconv"
	"strings"
	"sync"
)

// Collector takes snapshots. CPU percentages need two samples of
// /proc/stat, so it keeps the previous one; mu protects it.
type Collector struct {
	src  Source
	mu   sync.Mutex
	prev map[string]cpuTimes
}

type cpuTimes struct{ busy, idle uint64 }

// New is a Collector over src.
func New(src Source) *Collector {
	return &Collector{src: src, prev: map[string]cpuTimes{}}
}

// Take reads everything once. A file that cannot be read leaves its part
// empty rather than failing the whole page; a temperature that cannot be
// parsed leaves TempC nil, never a zero that reads like a measurement.
func (c *Collector) Take() Snapshot {
	s := Snapshot{
		Kernel: c.firstLine("/proc/version"),
		Load:   c.firstLine("/proc/loadavg"),
	}
	if celsius, ok := parseThermal(c.text("/proc/thermal")); ok {
		s.TempC = &celsius
	}
	s.UptimeSec = ParseUptime(c.firstLine("/proc/uptime"))
	s.CPUs, s.Switches = c.cpus()
	s.Memory = parseMeminfo(c.text("/proc/meminfo"))
	s.Mounts = parseMounts(c.text("/proc/mounts"))
	s.Processes = c.processes()
	return s
}

func (c *Collector) text(path string) string {
	b, err := c.src.ReadFile(path)
	if err != nil {
		return ""
	}
	return string(b)
}

func (c *Collector) firstLine(path string) string {
	line, _, _ := strings.Cut(c.text(path), "\n")
	return strings.TrimSpace(line)
}

// cpus is each cpuN line's busy share since the last call, and ctxt.
func (c *Collector) cpus() ([]CPU, uint64) {
	c.mu.Lock()
	defer c.mu.Unlock()
	var out []CPU
	var ctxt uint64
	for _, line := range strings.Split(c.text("/proc/stat"), "\n") {
		f := strings.Fields(line)
		if len(f) == 2 && f[0] == "ctxt" {
			ctxt, _ = strconv.ParseUint(f[1], 10, 64)
		}
		if len(f) < 5 || !strings.HasPrefix(f[0], "cpu") || f[0] == "cpu" {
			continue
		}
		now := timesOf(f)
		out = append(out, CPU{Name: f[0], BusyPct: busyBetween(c.prev[f[0]], now)})
		c.prev[f[0]] = now
	}
	return out, ctxt
}

// processes reads /proc/ps/by-pid, one directory per process.
func (c *Collector) processes() []Process {
	pids, err := c.src.ReadDir("/proc/ps/by-pid")
	if err != nil {
		return nil
	}
	out := make([]Process, 0, len(pids))
	for _, pid := range pids {
		at := "/proc/ps/by-pid/" + pid + "/"
		out = append(out, Process{
			PID: pid, PPID: c.firstLine(at + "ppid"), UID: c.firstLine(at + "uid"),
			Name:  c.firstLine(at + "name"),
			State: c.firstLine(at + "state"), MemoryBytes: c.firstLine(at + "memory_bytes"),
			AliveSec: c.firstLine(at + "time_alive"), Niceness: c.firstLine(at + "niceness"),
			FDs:   c.firstLine(at + "fds_opened"),
			CPUNs: c.firstLine(at + "cpu_ns"),
		})
	}
	return out
}
