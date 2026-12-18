package codec

import (
	"errors"
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// Errors the codec commands report, worded as GNU coreutils words them.
var (
	// errInvalidInput is base64/base32 -d given text outside the alphabet.
	errInvalidInput = errors.New("invalid input")
	// errSkipPastEnd is od -j beyond the end of all its input.
	errSkipPastEnd = errors.New("cannot skip past end of combined input")
	// errBadSize is a size argument (-j, -N, -w) that is not a number.
	errBadSize = errors.New("invalid size")
	// errBadEscape is a checksum line's name with an unknown \ escape.
	errBadEscape = errors.New("invalid escape")
)

// argumentError is an option given a value it cannot take: "invalid -j
// argument 'x'", "invalid wrap size: 'x'".
type argumentError struct {
	format string
	value  string
}

// Error is the message with the value quoted into it.
func (e argumentError) Error() string { return fmt.Sprintf(e.format, e.value) }

// newArgumentError is an argumentError for one option's value; format holds
// one %s for the value.
func newArgumentError(format, value string) error {
	return argumentError{format: format, value: value}
}

// badOdArgument is od's "invalid -X argument 'v'".
func badOdArgument(option byte, value string) error {
	return newArgumentError("invalid -"+string(option)+" argument '%s'", value)
}

// badTypeChar is od -t with a letter that names no type.
func badTypeChar(c byte, spec string) error {
	return newArgumentError("invalid character '"+string(c)+"' in type string '%s'", spec)
}

// badTypeSize is od -t with a size no integral type has.
func badTypeSize(spec string, size int) error {
	return newArgumentError("invalid type string '%s';\nthis system doesn't provide a "+
		fmt.Sprint(size)+"-byte integral type", spec)
}

// badRadix is od -A with something other than d, o, x or n.
func badRadix(value string) error {
	return newArgumentError("invalid output address radix '%s'; it must be one character from [doxn]", value)
}

// usageError is a command line the command does not take, worded: GNU
// prints it with a "Try --help" line and the status is 2.
type usageError struct {
	msg string
}

// Error is the message.
func (e usageError) Error() string { return e.msg }

// Unwrap makes a usageError a getopt.ErrUsage.
func (e usageError) Unwrap() error { return getopt.ErrUsage }

// extraOperand is "extra operand 'x'".
func extraOperand(op string) error {
	return usageError{msg: "extra operand '" + op + "'"}
}
