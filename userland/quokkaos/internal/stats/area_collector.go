package stats

import (
	"strconv"
	"sync"
)

// AreaCollector takes snapshots from the kernel's system-information area:
// a copy of memory, where Collector opens and parses some ten files a
// process. CPU shares need two pictures, so it keeps the previous times;
// mu protects them.
type AreaCollector struct {
	src  PictureSource
	mu   sync.Mutex
	prev []cpuTimes
}

// NewFromArea is an AreaCollector over src.
func NewFromArea(src PictureSource) *AreaCollector {
	return &AreaCollector{src: src}
}

// Take decodes one picture. A picture that cannot be had or read gives an
// empty snapshot: the page shows nothing rather than something invented.
func (c *AreaCollector) Take() Snapshot {
	b, err := c.src.Picture()
	if err != nil {
		return Snapshot{}
	}
	p, err := decodeSystemInfo(b)
	if err != nil {
		return Snapshot{}
	}
	p.snap.CPUs = c.shares(p.cpus)
	return p.snap
}

// shares is each hart's busy share since the last call (0 at the first).
func (c *AreaCollector) shares(now []cpuTimes) []CPU {
	c.mu.Lock()
	defer c.mu.Unlock()
	out := make([]CPU, 0, len(now))
	for i, t := range now {
		var before cpuTimes
		if i < len(c.prev) {
			before = c.prev[i]
		}
		out = append(out, CPU{Name: "cpu" + strconv.Itoa(i), BusyPct: busyBetween(before, t)})
	}
	c.prev = now
	return out
}
