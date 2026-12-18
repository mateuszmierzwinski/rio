package sed

import (
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// GNU sed's exit statuses.
const (
	exitOK       = 0
	exitBadUsage = 1 // a bad option or a bad script
	exitBadInput = 2 // an input file could not be read
	exitPanic    = 4 // an output file could not be written
)

// Errors sed reports.
var (
	// ErrNoScript is sed run with neither a script nor -e/-f.
	ErrNoScript = errors.New("no script specified")
	// ErrNoPrevRegex is an empty regex before any regex was used.
	ErrNoPrevRegex = errors.New("no previous regular expression")
	// ErrSpaceTooLarge is a pattern and hold space past maxSpace.
	ErrSpaceTooLarge = errors.New("memory exhausted: pattern and hold space exceed 256 MiB")
	// ErrNoInputFiles is -i given no file to edit.
	ErrNoInputFiles = errors.New("no input files")
	// ErrNotRegular is -i given something other than a regular file.
	ErrNotRegular = errors.New("not a regular file")
	// ErrTooManyLinks is --follow-symlinks meeting a loop of links.
	ErrTooManyLinks = errors.New("too many levels of symbolic links")
	// ErrStdinInPlace is -i given "-".
	ErrStdinInPlace = errors.New("couldn't edit -: not a regular file")
)

// GNU's wording of script errors.
const (
	msgUnknownCommand  = "unknown command: `%c'"
	msgUntermS         = "unterminated `s' command"
	msgUntermY         = "unterminated `y' command"
	msgUnknownSOpt     = "unknown option to `s'"
	msgUntermAddr      = "unterminated address regex"
	msgUnexpectedComma = "unexpected `,'"
	msgLineZero        = "invalid usage of line address 0"
	msgUnexpectedClose = "unexpected `}'"
	msgUnmatchedOpen   = "unmatched `{'"
	msgExtraChars      = "extra characters after command"
	msgExpectBackslash = "expected \\ after `a', `c' or `i'"
	msgMissingCommand  = "missing command"
	msgOneAddress      = "command only uses one address"
	msgColonNoAddr     = ": doesn't want any addresses"
	msgCommentNoAddr   = "comments don't accept any addresses"
	msgColonNoLabel    = "\":\" lacks a label"
	msgNoLabel         = "can't find label for jump to `%s'"
	msgMissingFile     = "missing filename in r/R/w/W commands"
	msgYLengths        = "strings for `y' command are different lengths"
	msgMultipleBang    = "multiple `!'s"
	msgBadRef          = "invalid reference \\%d on `s' command's RHS"
	msgZeroNth         = "number option to `s' command may not be zero"
	msgMultipleP       = "multiple `p' options to `s' command"
	msgMultipleG       = "multiple `g' options to `s' command"
	msgMultipleN       = "multiple number options to `s' command"
	msgECommand        = "e command not supported"
	msgEFlag           = "e option to `s' command not supported"
	msgSandbox         = "e/r/w commands disabled in sandbox mode"
	msgTooDeep         = "too many nested blocks"
)

// scriptError is a script refused while parsing. pos is the offset in the
// joined script where it was found; located is false for an error GNU
// reports without a place (a missing label).
type scriptError struct {
	pos     int
	msg     string
	located bool
}

// Error is the message alone; formatScriptError adds the place.
func (e *scriptError) Error() string { return e.msg }

// fileError is a file sed could not open or write, worded as GNU words it
// ("couldn't open file x: reason").
type fileError struct {
	op, name string
	err      error
}

// Error is "op name: reason".
func (e *fileError) Error() string { return e.op + " " + e.name + ": " + coreutils.ErrText(e.err) }

// Unwrap is the underlying reason.
func (e *fileError) Unwrap() error { return e.err }
