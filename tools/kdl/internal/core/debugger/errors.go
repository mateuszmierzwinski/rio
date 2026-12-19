package debugger

import "errors"

// The ways a conversation with the debugger goes wrong.
var (
	// ErrNoDebugger: the prompt did not come. The board is off, or its kernel
	// has no debugger, or is too broken to run one.
	ErrNoDebugger = errors.New("the debugger did not answer")
	// ErrNotRecord: a line of an answer that is not a record, which is how a
	// lost or mangled byte shows.
	ErrNotRecord = errors.New("not a record")
	// ErrTrailer: an answer whose KDL_END line is damaged.
	ErrTrailer = errors.New("bad end of an answer")
	// ErrBadCommand: a command the debugger's line cannot carry.
	ErrBadCommand = errors.New("a command is 1 to 126 printable ASCII characters")
	// ErrTooLong: an answer past maxAnswer.
	ErrTooLong = errors.New("the answer does not end")
	// ErrStaysStopped: `cont` was refused, as it is after a panic.
	ErrStaysStopped = errors.New("the machine does not go on")
)
