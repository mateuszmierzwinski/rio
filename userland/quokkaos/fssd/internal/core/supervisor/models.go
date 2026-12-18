package supervisor

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
)

// State is what a protocol server is doing.
type State string

// The states a server can be in.
const (
	StateStopped State = "stopped"
	StateRunning State = "running"
	StateError   State = "error"
)

// Status is one protocol's state as the panel shows it. Error is a fixed
// sentence, never an operating-system message or a path.
type Status struct {
	State State
	Error string
	Port  int
}

// instance is one started server. done is closed when its goroutine ends;
// state and errText are written by that goroutine under the supervisor's mu.
type instance struct {
	cfg     config.ProtocolConfig
	cancel  context.CancelFunc
	done    chan struct{}
	state   State
	errText string
}
