package daemon

import (
	"syscall"
	"time"
)

// SSDOptions are start-stop-daemon's options.
type SSDOptions struct {
	Exec       string
	Args       []string
	Pidfile    string
	MakePid    bool
	Background bool
	User       string
	Chdir      string
	Umask      int
	Stdout     string
	Stderr     string
	Retry      string
	Signal     string
	Name       string
	Wait       time.Duration // after a background start, how long it must survive
	Env        []string
}

// RetryStep is one step of a stop schedule: send Signal, then wait up to
// Wait for the process to go.
type RetryStep struct {
	Signal syscall.Signal
	Wait   time.Duration
}

// Exit statuses the two programs use.
const (
	ExitOK      = 0
	ExitFailed  = 1
	ExitUsage   = 2
	ExitRunning = 1 // --start when it already runs
)

// SuperviseOptions are supervise-daemon's options for one service.
type SuperviseOptions struct {
	Name          string
	Pidfile       string // the supervisor's own pidfile
	Command       []string
	User          string
	Chdir         string
	Log           string // where the service's output goes
	ReadyTCP      string
	ReadyFile     string
	ReadyTimeout  string
	RespawnPolicy string // no | on-failure | always
	RespawnDelay  string // 1s..30s, or one duration for a fixed delay
	RespawnMax    int    // starts allowed in a period; 0 keeps the default
	RespawnPeriod string
	StopTimeout   string
	Env           []string
}
