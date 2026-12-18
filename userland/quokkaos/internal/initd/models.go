package initd

import (
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// entry is one service as the supervisor holds it.
//
// The mutex is the supervisor's, not the entry's: a start touches the
// entry's state and the map together, and two locks would mean a defined
// order between them that every new call site has to remember.
type entry struct {
	file    *service.File
	policy  supervise.Policy
	state   supervise.State
	history supervise.History
	proc    Process
	ready   bool
	// restarts is the count since boot, which is what rc list reports. It
	// is not the crash-loop count: that one is a rate inside a window and
	// lives in history.
	restarts int
	lastExit int
	detail   string
}
