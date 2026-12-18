package sessions

import "errors"

// ErrRandom is a failure of the system's random source.
var ErrRandom = errors.New("sessions: cannot generate a token")
