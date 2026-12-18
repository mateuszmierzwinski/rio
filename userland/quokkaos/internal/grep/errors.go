package grep

import "errors"

// Errors grep is refused with before it reads anything.
var (
	// errNoPattern is a command line with no pattern at all.
	errNoPattern = errors.New("no pattern given")
	// errPerl is -P: Perl regular expressions are not part of this grep.
	errPerl = errors.New("-P (Perl regular expressions) is not supported")
	// errContextLength is a negative -A, -B or -C.
	errContextLength = errors.New("invalid context length argument")
	// errBinaryFiles is --binary-files with a type other than binary, text or without-match.
	errBinaryFiles = errors.New("unknown binary-files type")
	// errColor is --color with a value other than never, always or auto.
	errColor = errors.New("invalid argument for --color")
	// errDirLoop is a directory reached again below itself under -R.
	errDirLoop = errors.New("warning: recursive directory loop")
)
