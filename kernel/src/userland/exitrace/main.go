// exitrace — a process exits while its other threads are making threads.
//
// Every goroutine here locks itself to an OS thread and then ends, which
// makes the Go runtime retire that thread and clone another, so `clone`
// is in flight on every hart almost all the time. Meanwhile main waits a
// pseudo-random fraction of a millisecond and calls exit_group. A kernel
// that lets a thread already ended by that exit finish a `clone` makes a
// thread in a dying process that nothing waits for, and resumes it into
// freed page tables (docs/STABILITY.md K15) — the board then hangs. Run it
// in a loop; on a sound kernel every run just exits 0.
package main

import (
	"flag"
	"os"
	"runtime"
	"time"
)

var (
	spinners = flag.Int("spinners", 16, "goroutines making OS threads")
	seed     = flag.Int64("seed", time.Now().UnixNano(), "picks the exit delay")
)

func main() {
	flag.Parse()
	for i := 0; i < *spinners; i++ {
		go churnThreads()
	}
	time.Sleep(time.Duration(uint64(*seed)%2000) * time.Microsecond)
	os.Exit(0)
}

// churnThreads ends an OS thread each round (a goroutine that exits while
// locked takes its thread with it), so the runtime keeps cloning new ones.
func churnThreads() {
	for {
		done := make(chan struct{})
		go func() {
			runtime.LockOSThread()
			close(done) // returns still locked: the thread is retired
		}()
		<-done
	}
}
