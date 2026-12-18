package fields

import (
	"errors"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Errors the commands report, worded as GNU coreutils words them.
var (
	errEmptyTab          = errors.New("empty tab")
	errNoList            = errors.New("you must specify a list of bytes, characters, or fields")
	errOneList           = errors.New("only one type of list may be specified")
	errDelimChar         = errors.New("the delimiter must be a single character")
	errDelimNotFields    = errors.New("an input delimiter may be specified only when operating on fields")
	errSuppressNotFields = errors.New("suppressing non-delimited lines makes sense\n\tonly when operating on fields")
	errDecreasingRange   = errors.New("invalid decreasing range")
	errNoEndpoint        = errors.New("invalid range with no endpoint: -")
	errCountAllRepeated  = errors.New("printing all duplicated lines and repeat counts is meaningless")
	errFillInSet1        = errors.New("the [c*] repeat construct may not appear in string1")
	errMultipleFill      = errors.New("only one [c*] repeat construct may appear in string2")
	errEmptySet2         = errors.New("when not truncating set1, string2 must be non-empty")
	errSet2Class         = errors.New("when translating, the only character classes that may appear in\nstring2 are 'upper' and 'lower'")
	errUnsorted          = errors.New("input is not in sorted order")
	errEchoAndRange      = errors.New("cannot combine -e and -i options")
	errNoLines           = errors.New("no lines to repeat")
	errMemoryExhausted   = errors.New("memory exhausted")
	errSplitWays         = errors.New("cannot split in more than one way")
	errSuffixesExhausted = errors.New("output file suffixes exhausted")
)

// multiTabError is a -t separator longer than one character.
type multiTabError string

func (e multiTabError) Error() string {
	return "multi-character tab " + coreutils.QuoteAlways(string(e))
}

// incompatibleError is two ordering kinds asked of one sort key (-n with -g).
type incompatibleError string

func (e incompatibleError) Error() string { return "options '-" + string(e) + "' are incompatible" }

// invalidValueError is an option value or operand that does not parse:
// "invalid <what>: '<value>'".
type invalidValueError struct{ what, value string }

func (e invalidValueError) Error() string {
	return "invalid " + e.what + ": " + coreutils.QuoteAlways(e.value)
}

// operandError is a missing or an extra operand, with GNU's explanation.
type operandError struct {
	extra   bool
	operand string // the extra one, or the one a missing operand follows
	note    string
}

func (e operandError) Error() string {
	msg := "missing operand"
	if e.extra {
		msg = "extra operand " + coreutils.QuoteAlways(e.operand)
	} else if e.operand != "" {
		msg += " after " + coreutils.QuoteAlways(e.operand)
	}
	if e.note != "" {
		msg += "\n" + e.note
	}
	return msg
}

// trSetError is a tr SET that does not parse: a reversed range, an unknown
// class, a bad repeat count.
type trSetError struct{ problem, text string }

func (e trSetError) Error() string {
	switch e.problem {
	case "range":
		return "range-endpoints of " + coreutils.QuoteAlways(e.text) + " are in reverse collating sequence order"
	case "class":
		return "invalid character class " + coreutils.QuoteAlways(e.text)
	}
	return "invalid repeat count " + coreutils.QuoteAlways(e.text) + " in [c*n] construct"
}

// overwriteError is a split piece that is the input file itself.
type overwriteError string

func (e overwriteError) Error() string {
	return coreutils.QuoteAlways(string(e)) + " would overwrite input; aborting"
}

// suffixSlashError is a --additional-suffix holding a directory separator.
type suffixSlashError string

func (e suffixSlashError) Error() string {
	return "invalid suffix " + coreutils.QuoteAlways(string(e)) + ", contains directory separator"
}

// unsortedFileError is one input of comm or join found out of order.
type unsortedFileError struct {
	file string
	line int
	text string
}

func (e unsortedFileError) Error() string {
	return e.file + ":" + strconv.Itoa(e.line) + ": is not sorted: " + e.text
}

// trailingBackslashError is a paste -d LIST ending in a lone backslash.
type trailingBackslashError string

func (e trailingBackslashError) Error() string {
	return "delimiter list ends with an unescaped backslash: " + coreutils.Quote(string(e))
}

// errReported is a failure already reported to standard error.
var errReported = errors.New("reported")

// Why a sort -k KEYDEF does not parse.
var (
	errKeyFieldStart = errors.New("invalid number at field start")
	errKeyFieldZero  = errors.New("field number is zero")
	errKeyCharStart  = errors.New("invalid number after '.'")
	errKeyCharZero   = errors.New("character offset is zero")
	errStrayKeyChar  = errors.New("stray character in field spec")
)

// keySpecError is a sort -k KEYDEF that does not parse, and why.
type keySpecError struct {
	reason error
	spec   string
}

func (e keySpecError) Error() string {
	return e.reason.Error() + ": invalid field specification " + coreutils.QuoteAlways(e.spec)
}

// checkExtraError is a second input given to sort -c.
type checkExtraError string

func (e checkExtraError) Error() string {
	return "extra operand " + coreutils.QuoteAlways(string(e)) + " not allowed with -c"
}

// listError is a cut LIST item that does not parse: a value that is not a
// number, or (value "") a position of 0.
type listError struct {
	fields bool
	value  string
}

func (e listError) Error() string {
	switch {
	case e.value == "" && e.fields:
		return "fields are numbered from 1"
	case e.value == "":
		return "byte/character positions are numbered from 1"
	case e.fields:
		return "invalid field value " + coreutils.QuoteAlways(e.value)
	}
	return "invalid byte/character position " + coreutils.QuoteAlways(e.value)
}
