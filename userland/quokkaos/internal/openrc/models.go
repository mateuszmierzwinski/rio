package openrc

import (
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ready"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// Config is one run of openrc-run: a script and the command to run in it.
type Config struct {
	// Root is the file system's root ("" is /): image builders and tests
	// point it at a tree. The script path is used as given.
	Root    string
	Script  string
	Args    []string // the command (start, stop …) and its arguments
	Environ []string // the caller's environment; only Passthrough reaches the script
	Stdin   io.Reader
	Stdout  io.Writer
	Stderr  io.Writer
	Procs   port.ProcessRunner
	FS      port.FileSystem
	Signals port.SignalSource
	Prober  ready.Prober
	Now     func() time.Time
	Sleep   func(time.Duration)
	State   StateStore
	Paths   PathOps
}

// Service is a service's name as its script's file name gives it:
// net.eth0 is instance eth0 of base net.
type Service struct {
	Name     string
	Base     string
	Instance string
}

// Paths are where one service's files and state live.
type Paths struct {
	Conf      string // rc.conf
	ConfdBase string // conf.d/<base>
	Confd     string // conf.d/<name>
	SvcDir    string // the state directory, /run/openrc
	Pidfiles  string // where supervise-daemon keeps its own pidfile, /run
}

// rcContext is what openrc-run's built-ins share: the service, its paths
// and the configuration they were started with.
type rcContext struct {
	svc   Service
	paths Paths
	cfg   Config
	deps  Deps // what depend() records; nil outside the depend command
}

// optionVar maps a script variable to the daemon option that carries it.
type optionVar struct {
	variable string
	flag     string
}

// State is a service state, and the directory under the state directory
// that holds a service in it.
type State string

// The states a service moves through.
const (
	Started  State = "started"
	Stopped  State = "stopped"
	Starting State = "starting"
	Stopping State = "stopping"
	FailedSt State = "failed"
	Inactive State = "inactive"
)

// AllStates is every state directory, so marking one clears the others.
var AllStates = []State{Started, Starting, Stopping, FailedSt, Inactive}

// The status codes OpenRC's `status` returns.
const (
	StatusStarted = 0
	StatusStopped = 3
	StatusCrashed = 32
)
