package runtimesource

// Runtime is what this adapter needs from the Go runtime. It is an
// interface so that a test gets fixed numbers: a reading of the real heap
// is different on every run, and a test asserting on it would be asserting
// on the allocator.
type Runtime interface {
	NumCPU() int
	NumGoroutine() int
	// Memory is the daemon's heap in use and its whole footprint, in
	// bytes.
	Memory() (heap, sys uint64)
}
