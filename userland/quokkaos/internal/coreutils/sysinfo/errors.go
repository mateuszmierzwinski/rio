package sysinfo

import (
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Errors the commands report.
var (
	// errInvalidInterval is a sleep operand that is no time interval.
	errInvalidInterval = errors.New("invalid time interval")
	// errInvalidDate is a date string date cannot read.
	errInvalidDate = errors.New("invalid date")
	// errInvalidSignal is a signal name or number kill does not know.
	errInvalidSignal = errors.New("invalid signal")
	// errInvalidNumber is an operand that is no number of the kind wanted.
	errInvalidNumber = errors.New("invalid number")
	// errNoSuchUser is a user name /etc/passwd does not list.
	errNoSuchUser = errors.New("no such user")
)

// exprError is a failure of expr: its message and the status GNU's expr
// exits with for it (2 for an invalid expression, 3 for any other error).
type exprError struct {
	msg    string
	status int
}

// Error is the message, as expr prints it after "expr: ".
func (e *exprError) Error() string { return e.msg }

// syntaxError is an invalid expression: status 2.
func syntaxError(msg string) *exprError { return &exprError{msg: msg, status: 2} }

// optionError is an option a hand-parsed command (env, kill) refuses,
// worded as getopt words it.
type optionError struct{ msg string }

// Error is getopt's message.
func (e *optionError) Error() string { return e.msg }

// errUnrecognized is a long option the command does not take.
func errUnrecognized(word string) error {
	return &optionError{msg: "unrecognized option " + coreutils.QuoteAlways(word)}
}

// errInvalidLetter is a short option the command does not take.
func errInvalidLetter(c byte) error {
	return &optionError{msg: "invalid option -- " + coreutils.QuoteAlways(string(c))}
}

// errNeedsArgument is an option given without its value.
func errNeedsArgument(word string) error {
	return &optionError{msg: "option requires an argument -- " + coreutils.QuoteAlways(word)}
}
