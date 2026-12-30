package l2cap

import "errors"

// Sentinel errors of putting frames together.
var (
	// ErrTooLong is a frame that says it is longer than MaxFrame, or a payload too long to frame.
	ErrTooLong = errors.New("l2cap: a frame longer than is taken")
	// ErrOutOfStep is a piece that goes on with a frame that was never begun, or one that overruns its frame.
	ErrOutOfStep = errors.New("l2cap: a piece that fits no frame")
)
