// init — QuokkaOS as PID 1.
//
// The composition root: the only file permitted to name concrete types, and
// where the whole dependency graph is wired. Everything it does beyond
// wiring is in the packages under internal/, which is what makes the boot
// order, the restart arithmetic and the control protocol testable without a
// board.
//
// **This process must never exit.** Not on a panic in a request handler, not
// on a service that cannot start, not on a filesystem that is read-only. A
// kernel whose PID 1 exits panics, so every error path here logs and
// continues.
package main

import (
	"flag"
	"fmt"
	"os"
	"path"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/proc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
)

// initErrorFormat is how init reports an error it carries on past.
const initErrorFormat = "init: %v"

var (
	etc       = flag.String("etc", "/etc", "where init.d, conf.d, rc.conf and runlevels live")
	sock      = flag.String("socket", control.SocketPath, "the control socket rc connects to")
	level     = flag.String("runlevel", "default", "the runlevel to start")
	oneShot   = flag.Bool("one-shot", false, "start the runlevel, report, and exit (for testing)")
	reapOnly  = flag.Bool("reap-only", false, "reap orphans and exit, for checking the syscall works")
	state     = flag.String("state", "/run", "where runtime state (openrc's, the deptree cache) lives")
	openrcRun = flag.String("openrc-run", "/sbin/openrc-run", "the program that runs service scripts")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "QuokkaOS init: PID 1. Starts a runlevel in dependency order,\n")
		fmt.Fprintf(os.Stderr, "supervises what it started, and answers rc over a Unix socket.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	logf := func(format string, args ...any) {
		fmt.Printf(format+"\n", args...)
	}
	logf("init: QuokkaOS on %s, runlevel %s", proc.Hostname(), *level)
	if *reapOnly {
		logf("init: reaped %d orphans", proc.ReapOrphans())
		return
	}
	runScripts(etcRoot(), osfs.Files{}, logf)
}

// etcRoot is the runlevel layout under -etc.
func etcRoot() runlevel.Root {
	return runlevel.Root{InitD: path.Join(*etc, "init.d"), ConfD: path.Join(*etc, "conf.d"),
		Runlevels: path.Join(*etc, "runlevels")}
}
