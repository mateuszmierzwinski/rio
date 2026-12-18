// Package runtimesource reports what the Go runtime knows, and is careful
// about whose numbers those are.
//
// The processor count is the machine's: it comes from the kernel's answer
// to the runtime's own question, so it is a measurement of the board. The
// memory figures are **the daemon's** — its heap and what it has taken
// from the kernel — and they are labelled `ScopeDaemon` for that reason.
// Reporting a process's heap as a board's memory would be the most
// plausible lie this console could tell, which is exactly why the scope is
// part of the wire contract rather than a convention in the drawing code.
package runtimesource

import (
	"runtime"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// uptime is the daemon's clock: nanoseconds since it started.
type uptime struct {
	started time.Time
}

// UptimeNanos is how long the daemon has been running.
func (u uptime) UptimeNanos() int64 { return time.Since(u.started).Nanoseconds() }

// NewUptime is the daemon's own clock as the core's Clock port.
//
// It is the only time the board can report honestly. The VisionFive 2 has
// no real-time clock, so a wall-clock timestamp from it would be seconds
// since boot formatted as a date — a number that looks authoritative and
// is wrong by decades. The console stamps arrival with its own clock
// instead.
func NewUptime(started time.Time) metrics.Clock { return uptime{started: started} }

// goRuntime is the real runtime.
type goRuntime struct{}

// NumCPU is how many processors the kernel offers this process.
func (goRuntime) NumCPU() int { return runtime.NumCPU() }

// NumGoroutine is how many goroutines the daemon is running.
func (goRuntime) NumGoroutine() int { return runtime.NumGoroutine() }

// Memory is the daemon's heap in use and what it has taken from the
// kernel in total.
func (goRuntime) Memory() (heap, sys uint64) {
	var stats runtime.MemStats
	runtime.ReadMemStats(&stats)
	return stats.HeapAlloc, stats.Sys
}

// GoRuntime is the real runtime as the Runtime port.
func GoRuntime() Runtime { return goRuntime{} }

// source is the Source port over a Runtime.
type source struct {
	rt Runtime
}

// New wires a runtime into the core's Source port.
func New(rt Runtime) metrics.Source { return &source{rt: rt} }

// Name is where these numbers come from. It says "go runtime" and not a
// file, because a reader who sees that knows at once that it is the
// daemon's own view and not the kernel's bookkeeping.
func (s *source) Name() string { return "go runtime" }

// Provides is the four numbers the runtime can answer for, one of them the
// machine's and three of them the daemon's.
func (s *source) Provides() []metrics.Descriptor {
	return []metrics.Descriptor{
		{Key: proto.KeyCPUCount, Label: "Processors", Unit: metrics.UnitCount, Scope: metrics.ScopeSystem},
		{Key: proto.KeyDaemonHeapBytes, Label: "Daemon heap in use", Unit: metrics.UnitBytes, Scope: metrics.ScopeDaemon},
		{Key: proto.KeyDaemonSysBytes, Label: "Daemon memory from kernel", Unit: metrics.UnitBytes, Scope: metrics.ScopeDaemon},
		{Key: proto.KeyDaemonRoutines, Label: "Daemon goroutines", Unit: metrics.UnitCount, Scope: metrics.ScopeDaemon},
	}
}

// Read answers all four. It cannot fail: the runtime always knows these,
// which is precisely why they are the only numbers this daemon can report
// on a kernel that has no /proc to speak of.
func (s *source) Read() ([]metrics.Sample, error) {
	heap, sys := s.rt.Memory()
	return []metrics.Sample{
		{Key: proto.KeyCPUCount, Value: float64(s.rt.NumCPU()), Note: "as the kernel offers them to the daemon"},
		{Key: proto.KeyDaemonHeapBytes, Value: float64(heap), Note: "the daemon's own heap, not the board's memory"},
		{Key: proto.KeyDaemonSysBytes, Value: float64(sys), Note: "the daemon's own footprint, not the board's memory"},
		{Key: proto.KeyDaemonRoutines, Value: float64(s.rt.NumGoroutine())},
	}, nil
}
