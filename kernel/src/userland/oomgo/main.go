// oomgo — memory exhaustion from user space, which the kernel must survive.
//
// It takes memory a chunk at a time and writes every page of each chunk, so
// nothing is left to overcommit: the frames are really taken. It reports how
// far it got every gigabyte. The outcome that matters is not this program's
// (it is expected to die — a failed mmap is a Go "out of memory", a fault
// the kernel cannot back is a signal) but the machine's: still answering,
// and every frame back once the process is gone.
package main

import (
	"flag"
	"fmt"
	"os"
	"runtime"
)

const (
	chunkBytes = 64 << 20 // 64 MiB: large enough that the walk is quick, small enough to land near the edge
	pageBytes  = 4096
)

var limitMiB = flag.Int("limit", 0, "stop after this many MiB (0: until the kernel refuses)")

// touch writes one byte per page, so every page of the chunk is backed.
func touch(b []byte) {
	for i := 0; i < len(b); i += pageBytes {
		b[i] = byte(i >> 12)
	}
}

// grab takes chunks until the limit, or until the runtime or the kernel stops it.
func grab(limit int) int {
	var kept [][]byte
	total := 0
	for limit == 0 || total < limit {
		b := make([]byte, chunkBytes)
		touch(b)
		kept = append(kept, b)
		total += chunkBytes >> 20
		if total%1024 == 0 {
			fmt.Printf("oomgo: %d MiB held\n", total)
		}
	}
	runtime.KeepAlive(kept) // every chunk stays held until the end
	return total
}

func main() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-limit MiB]\n\nTakes memory until the kernel refuses.\n\n", os.Args[0])
		flag.PrintDefaults()
	}
	flag.Parse()
	fmt.Printf("oomgo: stopped at %d MiB\n", grab(*limitMiB))
}
