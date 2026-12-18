// qservice — a service that exists to be supervised.
//
// The board test needs three services whose behaviour it can predict: one
// that becomes ready only after a delay, two that simply run, and one that
// dies so the restart can be observed. A real program would do, but the
// board's filesystem holds only what the fixture put there, and one small
// binary covering all three cases is less to carry than three.
//
// It prints what it is doing to stdout, which init captures into the
// service's log — so a board test asserting on the console reads init's
// lines, and a human debugging a failure can read the service's.
package main

import (
	"flag"
	"fmt"
	"os"
	"time"
)

var (
	name     = flag.String("name", "qservice", "what to call myself in the log")
	touch    = flag.String("touch", "", "a file to create after -delay, for a readiness check")
	delay    = flag.Duration("delay", 0, "how long to wait before becoming ready")
	dieAfter = flag.Duration("die-after", 0, "exit non-zero after this long, to be restarted")
	run      = flag.Duration("run", time.Hour, "how long to stay up")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "A service that exists to be supervised, for the board test.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	fmt.Printf("%s: started, pid %d\n", *name, os.Getpid())
	if *delay > 0 {
		time.Sleep(*delay)
	}
	if *touch != "" {
		if err := os.WriteFile(*touch, []byte("ready\n"), 0o644); err != nil {
			fmt.Printf("%s: cannot write %s: %v\n", *name, *touch, err)
			os.Exit(1)
		}
		fmt.Printf("%s: ready, wrote %s\n", *name, *touch)
	}
	if *dieAfter > 0 {
		time.Sleep(*dieAfter)
		fmt.Printf("%s: exiting 1 on purpose\n", *name)
		os.Exit(1)
	}
	time.Sleep(*run)
	fmt.Printf("%s: done\n", *name)
}
