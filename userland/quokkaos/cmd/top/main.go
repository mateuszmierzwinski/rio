// top shows the running processes and how busy the machine is, refreshed
// until q is typed: QuokkaOS's top, over minikern's /proc.
package main

import (
	"flag"
	"fmt"
	"os"
	"os/signal"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/procfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

var (
	delay      = flag.Float64("d", 2, "seconds between screens")
	iterations = flag.Int("n", 0, "screens to draw, then exit (0: until q; 1 with -b)")
	batch      = flag.Bool("b", false, "batch mode: plain screens one after another, for a pipe or a log")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-b] [-d seconds] [-n count]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Shows processes, CPU and memory, refreshed until q is typed.\n")
		fmt.Fprintf(os.Stderr, "%%CPU is user-mode time: minikern does not charge kernel time per process.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *delay <= 0 || *iterations < 0 {
		flag.Usage()
		os.Exit(2)
	}
	opts := options{delay: time.Duration(*delay * float64(time.Second)), iterations: *iterations, batch: *batch}
	if opts.batch && opts.iterations == 0 {
		opts.iterations = 1
	}
	term := newTTYTerminal(os.Stdin)
	restoreOnSignal(term)
	newMonitor(stats.New(procfs.Files{}), procfs.Files{}, term, os.Stdout, opts, time.Now).Run()
	term.Restore()
}

// restoreOnSignal gives the terminal back before ^C or a kill ends top, so
// the shell is not left without echo. The goroutine waits for one signal
// and exits the process; it is the process's for its whole life.
func restoreOnSignal(term terminal) {
	sigs := make(chan os.Signal, 1) // signal.Notify needs a buffer of one
	signal.Notify(sigs, syscall.SIGINT, syscall.SIGTERM, syscall.SIGHUP)
	go func() {
		s := <-sigs
		term.Restore()
		os.Exit(128 + int(s.(syscall.Signal)))
	}()
}
