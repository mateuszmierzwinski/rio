// supervise-daemon — starts a service's command and keeps it running:
// restarts with backoff by policy, gives up past a rate of failures, waits
// for readiness, and captures output in a rotated log. It is init's own
// supervisor (internal/initd) over one service, as a program a service
// script runs:
//
//	supervise-daemon <name> --start [options] -- /path/to/command args
//	supervise-daemon <name> --stop|--status [--pidfile p]
//
// --start returns once the service is ready (0) or has failed (1); the
// supervisor stays behind in a session of its own.
package main

import (
	"flag"
	"fmt"
	"os"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/daemonos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/daemon"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
)

var (
	start         = flag.Bool("start", false, "start and supervise the service")
	stop          = flag.Bool("stop", false, "stop the service and its supervisor")
	status        = flag.Bool("status", false, "exit 0 if supervised, 3 if stopped, 32 if it gave up")
	pidfile       = flag.String("pidfile", "", "the supervisor's pidfile (default /run/supervise-<name>.pid)")
	user          = flag.String("user", "", "run the service as user[:group]")
	chdir         = flag.String("chdir", "", "the service's working directory")
	stdoutLog     = flag.String("stdout", "", "the service's log (default /var/log/<name>.log)")
	stderrLog     = flag.String("stderr", "", "the service's error log; the same file as --stdout when both are given")
	readyTCP      = flag.String("ready-tcp", "", "ready once this address accepts a connection (\":8131\")")
	readyFile     = flag.String("ready-file", "", "ready once this file exists")
	readyTimeout  = flag.String("ready-timeout", "", "how long readiness may take (10s)")
	respawnPolicy = flag.String("respawn-policy", "", "no | on-failure (default) | always")
	respawnDelay  = flag.String("respawn-delay", "", "delay before a restart: 1s..30s doubles between the bounds")
	respawnMax    = flag.Int("respawn-max", 0, "starts allowed per --respawn-period before giving up (5)")
	respawnPeriod = flag.String("respawn-period", "", "the window --respawn-max counts in (60s)")
	stopTimeout   = flag.String("stop-timeout", "", "how long the service may take to stop before SIGKILL (10s)")
	logCap        = flag.Int64("log-cap", 256*1024, "bytes the log may reach before it is rotated")
	supervising   = flag.Bool("supervise", false, "internal: be the supervisor (the detached half of --start)")
)

func init() {
	flag.String("umask", "", "accepted for OpenRC compatibility and ignored: the board's kernel has no umask(2)")
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s <name> --start|--stop|--status [options] [-- command args]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Starts a service and keeps it running.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	name, ok := parseArgs()
	if !ok {
		flag.Usage()
		os.Exit(daemon.ExitUsage)
	}
	o := options(name)
	switch {
	case *supervising:
		os.Exit(superviseChild(o))
	case *start:
		os.Exit(startDetached(o))
	case *stop:
		os.Exit(stopSupervisor(o))
	case *status:
		os.Exit(daemon.SupervisorStatus(daemonos.Pids{}, daemonos.Procs{}, o.Pidfile))
	}
	flag.Usage()
	os.Exit(daemon.ExitUsage)
}

// parseArgs takes the service name (the first argument) and the options.
func parseArgs() (string, bool) {
	if len(os.Args) < 2 || strings.HasPrefix(os.Args[1], "-") || !openrc.ValidName(os.Args[1]) {
		return "", false
	}
	if err := flag.CommandLine.Parse(os.Args[2:]); err != nil {
		return "", false
	}
	return os.Args[1], true
}

// options gathers the flags; defaults that depend on the name are applied.
func options(name string) daemon.SuperviseOptions {
	o := daemon.SuperviseOptions{Name: name, Pidfile: *pidfile, Command: flag.Args(), User: *user, Chdir: *chdir,
		Log: *stdoutLog, ReadyTCP: *readyTCP, ReadyFile: *readyFile, ReadyTimeout: *readyTimeout,
		RespawnPolicy: *respawnPolicy, RespawnDelay: *respawnDelay, RespawnMax: *respawnMax,
		RespawnPeriod: *respawnPeriod, StopTimeout: *stopTimeout, Env: os.Environ()}
	if o.Pidfile == "" {
		o.Pidfile = "/run/supervise-" + name + ".pid"
	}
	if o.Log == "" {
		o.Log = *stderrLog
	}
	if o.Log == "" {
		o.Log = "/var/log/" + name + ".log"
	}
	return o
}
