package lines

import (
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Errors the commands refuse their arguments with.
var (
	// ErrInvalidCount is a count (head -n, tail -c, fold -w …) that is no
	// number, or one too large.
	ErrInvalidCount = errors.New("invalid count")
	// ErrInvalidTabStops is a tab list that is not ascending positive numbers.
	ErrInvalidTabStops = errors.New("invalid tab stops")
	// ErrEmptySeparator is tac -s "".
	ErrEmptySeparator = errors.New("separator cannot be empty")
	// ErrInvalidStyle is an nl numbering style other than a, t, n or pBRE.
	ErrInvalidStyle = errors.New("invalid numbering style")
	// ErrInvalidFormat is an nl number format other than ln, rn or rz.
	ErrInvalidFormat = errors.New("invalid line numbering format")
	// ErrInvalidFloat is a seq operand that is no number.
	ErrInvalidFloat = errors.New("invalid floating point argument")
	// ErrNotANumber is a seq operand of NaN.
	ErrNotANumber = errors.New("invalid 'not-a-number' argument")
	// ErrZeroIncrement is seq with an increment of zero.
	ErrZeroIncrement = errors.New("invalid Zero increment value")
	// ErrNoDirective is a seq -f format with no % conversion.
	ErrNoDirective = errors.New("has no % directive")
	// ErrManyDirectives is a seq -f format with more than one conversion.
	ErrManyDirectives = errors.New("has too many % directives")
	// ErrUnknownDirective is a seq -f conversion other than e, f or g.
	ErrUnknownDirective = errors.New("has an unknown % directive")
	// ErrWidthAndFormat is seq -w together with -f.
	ErrWidthAndFormat = errors.New("format string may not be specified when printing equal width strings")
	// ErrTruncated is a followed file that became shorter.
	ErrTruncated = errors.New("file truncated")
	// ErrNoFilesLeft is tail -f with every operand failed.
	ErrNoFilesLeft = errors.New("no files remaining")
	// ErrWriteError prefixes a failure to write standard output.
	ErrWriteError = errors.New("write error")
)

// invalidValueError is an option value refused, worded as GNU words it:
// "invalid number of lines: 'x'".
type invalidValueError struct {
	what, value string
	class       error
}

// Error is "what: 'value'", the value made safe to print.
func (e invalidValueError) Error() string {
	return e.what + ": " + coreutils.QuoteAlways(e.value)
}

// Unwrap is the sentinel naming the kind of value refused.
func (e invalidValueError) Unwrap() error { return e.class }
