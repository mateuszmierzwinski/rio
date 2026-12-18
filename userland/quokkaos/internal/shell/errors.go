package shell

import (
	"errors"
	"fmt"
	"strconv"
	"syscall"
)

// exitError ends the shell — `exit`, a fatal error, set -e — with a status.
type exitError struct{ code int }

func (e *exitError) Error() string { return "exit " + strconv.Itoa(e.code) }

// returnError leaves a function or a dot script with a status.
type returnError struct{ code int }

func (e *returnError) Error() string { return "return " + strconv.Itoa(e.code) }

// loopError is `break n` (brk) or `continue n`, unwinding to its loop.
type loopError struct {
	n   int
	brk bool
}

func (e *loopError) Error() string { return "break/continue" }

// unboundError is a read of an unset variable under set -u.
type unboundError struct{ name string }

func (e *unboundError) Error() string { return e.name + ": unbound variable" }

// Errors the evaluator reports.
var (
	// errAbort abandons the current command line of an interactive shell,
	// where an error that would end a script does not end the session.
	errAbort         = errors.New("command line abandoned")
	errReadonly      = errors.New("readonly variable")
	errTooLarge      = errors.New("expansion too large")
	errTooDeep       = errors.New("maximum nesting level exceeded")
	errNoClobber     = errors.New("cannot overwrite existing file")
	errNotIdentifier = errors.New("not a valid identifier")
	// errBadFd is a descriptor that is not open (printed through errText,
	// as "Bad file descriptor").
	errBadFd error = syscall.EBADF
	// errCommandFailed abandons one command with status 1 after its error
	// was reported, without ending the script.
	errCommandFailed = errors.New("command failed")
	// errBadCount is a head or tail count that is not a number of lines or
	// bytes (negative, or not a number at all).
	errBadCount = errors.New("invalid number of lines or bytes")
	// errBadOption is an option a builtin (head, tail, date) does not know.
	errBadOption = errors.New("unknown option")
	// errMissingCount is -n or -c last on the line, with no number after it.
	errMissingCount = errors.New("option needs a number")
)

// assignError is an assignment refused (a readonly variable) inside an
// arithmetic expression.
type assignError struct {
	name string
	err  error
}

func (e *assignError) Error() string { return e.name + ": " + e.err.Error() }

// msgNamed is the shape of most error messages: what, then what is wrong.
const msgNamed = "%s: %s"

// optionError is a head or tail option refused: the sentinel, and the word
// that was wrong.
func optionError(sentinel error, word string) error {
	return fmt.Errorf("%w: %s", sentinel, word)
}
