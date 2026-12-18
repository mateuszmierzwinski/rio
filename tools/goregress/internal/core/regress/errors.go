package regress

import "errors"

// ErrNotReady is the board not answering at all within
// RunOptions.ReadyTimeout (a service that never starts is a failed check, not
// this error).
var ErrNotReady = errors.New("regress: the board did not become ready in time")

// ErrNoPower is a boot run without a Power port to cycle the board with.
var ErrNoPower = errors.New("regress: boot requested but no power control was given")
