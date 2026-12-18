package grep

import (
	"bufio"
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// matchMode is how a pattern is read: -G, -E, -F or -P.
type matchMode int

const (
	modeBasic matchMode = iota
	modeExtended
	modeFixed
	modePerl
)

// nameMode is whether output lines carry the file name: -H, -h or the default.
type nameMode int

const (
	namesAuto nameMode = iota
	namesShown
	namesHidden
)

// recurseMode is -r (links below the operands skipped), -R (followed) or none.
type recurseMode int

const (
	recurseNone recurseMode = iota
	recursePhysical
	recurseLogical
)

// binaryMode is --binary-files: binary (the default), text (-a) or
// without-match (-I).
type binaryMode int

const (
	binaryBinary binaryMode = iota
	binaryText
	binaryWithoutMatch
)

// options are grep's command line, read once.
type options struct {
	mode                                  matchMode
	patterns, patternFiles                []string
	ignoreCase, wordRegexp, lineRegexp    bool
	invert, count, listMatch, listNoMatch bool
	only, quiet, noMessages               bool
	lineNumber, byteOffset                bool
	names                                 nameMode
	label                                 string
	maxCount                              int
	after, before, context                int
	nullName, nullData, initialTab        bool
	color                                 string
	lineBuffered, binaryNoop              bool
	recurse                               recurseMode
	includes, excludes, excludeDirs       []string
	binary                                binaryMode
}

// grepTool is grep, egrep or fgrep: the mode is the one the name implies,
// which -E, -F, -G or -P given later still override.
type grepTool struct {
	mode matchMode
}

// dirID is a directory's identity, to notice a symbolic-link loop under -R.
type dirID struct {
	dev, ino uint64
}

// session is one grep run: what it was asked, where it writes and how it
// has gone so far.
type session struct {
	ctx        context.Context
	env        *coreutils.Env
	o          *options
	m          lineMatcher
	out        *bufio.Writer
	eol        byte
	showNames  bool
	selected   bool // a line (or, under -L, a file) was selected: status 0
	failed     bool // an error was reported: status 2
	done       bool // -q matched, or ctx ended: stop everything
	printedAny bool // a line went out: the next distant group gets "--"
	ancestors  map[dirID]bool
}

// ctxLine is a line kept for -B, with where it was.
type ctxLine struct {
	text           []byte
	lineno, offset int64
}

// fileScan is one input being searched.
type fileScan struct {
	s              *session
	name           string
	binary         bool
	lineno, offset int64
	count          int64
	before         []ctxLine
	afterLeft      int
	lastOut        int64 // the number of the last line printed, 0 for none
	maxed, stop    bool
	buf            []byte
}
