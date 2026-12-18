package fileops

import "errors"

// Errors the commands of this package report.
var (
	// errBadMode is a chmod, mkdir or install mode that does not parse.
	errBadMode = errors.New("invalid mode")
	// errBadDate is a touch -d or -t time that does not parse.
	errBadDate = errors.New("invalid date format")
	// errBadNumber is a dd size or count that does not parse or overflows.
	errBadNumber = errors.New("invalid number")
	// errBadConv is a dd conv= word it does not know.
	errBadConv = errors.New("invalid conversion")
	// errCaseConflict is dd's conv=lcase,ucase together.
	errCaseConflict = errors.New("cannot combine lcase and ucase")
	// errBadStatus is a dd status= level it does not know.
	errBadStatus = errors.New("invalid status level")
	// errBadPreserve is a cp --preserve attribute it does not know.
	errBadPreserve = errors.New("invalid argument for --preserve")
	// errBadOperand is a dd operand that is not key=value with a known key.
	errBadOperand = errors.New("unrecognized operand")
	// errHandled is a failure whose message has already been printed.
	errHandled = errors.New("reported")
)
