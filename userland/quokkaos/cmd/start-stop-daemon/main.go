// start-stop-daemon — starts and stops daemons for OpenRC service scripts:
// by pidfile or program name, as another user, in the background, with a
// signal schedule for stopping. Clustered short options (-Sb) are not
// accepted; give each one separately.
package main

import (
	"flag"
	"fmt"
	"os"
	"strconv"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/daemonos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/daemon"
)

var (
	start, stop, makePid, background bool
	exe, pidfile, user, chdir        string
	stdout, stderr, retry, sig, name string
	umaskText                        string
	waitMs                           int
)

func init() {
	flag.BoolVar(&start, "start", false, "start the program (also -S)")
	flag.BoolVar(&start, "S", false, "start the program")
	flag.BoolVar(&stop, "stop", false, "stop the program (also -K)")
	flag.BoolVar(&stop, "K", false, "stop the program")
	flag.BoolVar(&makePid, "make-pidfile", false, "write the started program's pid to --pidfile (also -m)")
	flag.BoolVar(&makePid, "m", false, "write the pidfile")
	flag.BoolVar(&background, "background", false, "start detached, in a session of its own (also -b)")
	flag.BoolVar(&background, "b", false, "start detached")
	stringFlag(&exe, "exec", "x", "the program")
	stringFlag(&pidfile, "pidfile", "p", "the pidfile")
	stringFlag(&user, "user", "u", "run as user[:group]")
	stringFlag(&user, "chuid", "c", "run as user[:group] (an alias of --user)")
	stringFlag(&chdir, "chdir", "d", "working directory")
	stringFlag(&stdout, "stdout", "1", "append standard output to this file")
	stringFlag(&stderr, "stderr", "2", "append standard error to this file")
	stringFlag(&retry, "retry", "R", "stop schedule: seconds, or SIG/secs/SIG/secs …")
	stringFlag(&sig, "signal", "s", "first signal of the stop schedule (TERM)")
	stringFlag(&name, "name", "n", "stop the processes running this program name")
	stringFlag(&umaskText, "umask", "k", "file-creation mask for the program, octal (022)")
	flag.IntVar(&waitMs, "wait", 0, "after a background start, milliseconds it must stay alive (also -w)")
	flag.IntVar(&waitMs, "w", 0, "milliseconds it must stay alive")
	flag.Usage = usage
}

// stringFlag registers a string option under its long and short names.
func stringFlag(p *string, long, short, usage string) {
	flag.StringVar(p, long, "", usage)
	flag.StringVar(p, short, "", usage)
}

func usage() {
	fmt.Fprintf(os.Stderr, "Usage: %s --start|--stop [options] [-- args]\n\n", os.Args[0])
	fmt.Fprintf(os.Stderr, "Starts or stops a daemon for an OpenRC service script.\n\nOptions:\n")
	flag.PrintDefaults()
}

func main() {
	flag.Parse()
	if start == stop {
		usage()
		os.Exit(daemon.ExitUsage)
	}
	ssd := daemon.SSD{Procs: daemonos.Procs{}, Pids: daemonos.Pids{}, Clock: daemonos.Clock{}, Files: osfs.Store{},
		Log: func(format string, args ...any) { fmt.Fprintf(os.Stderr, format+"\n", args...) }}
	o := daemon.SSDOptions{Exec: exe, Args: flag.Args(), Pidfile: pidfile, MakePid: makePid, Background: background,
		User: user, Chdir: chdir, Umask: parseUmask(umaskText), Stdout: stdout, Stderr: stderr, Retry: retry, Signal: sig, Name: name,
		Wait: time.Duration(waitMs) * time.Millisecond, Env: os.Environ()}
	if start {
		os.Exit(ssd.Start(o))
	}
	os.Exit(ssd.Stop(o))
}

// parseUmask reads an octal mask; -1 (keep this process's) when absent or
// unreadable.
func parseUmask(s string) int {
	v, err := strconv.ParseInt(s, 8, 32)
	if err != nil || v < 0 || v > 0o777 {
		return -1
	}
	return int(v)
}
