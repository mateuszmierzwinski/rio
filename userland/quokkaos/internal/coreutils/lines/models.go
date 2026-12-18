package lines

import (
	"bufio"
	"context"
	"io"
	"regexp"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// bufSize is the read and write buffer of every command: 32 KiB, enough to
// keep system calls few without holding much memory.
const bufSize = 32 << 10

// session is one run of a command: what it runs with, and its buffered
// standard output. flushOnRead flushes out before every input read.
type session struct {
	ctx         context.Context
	env         *coreutils.Env
	name        string
	out         *bufio.Writer
	flushOnRead bool
}

// pollReader is an input that stops when ctx ends; before, when set, runs
// ahead of every read.
type pollReader struct {
	ctx    context.Context
	r      io.Reader
	before func()
}

// catOptions are cat's switches, after -A, -e and -t are expanded.
type catOptions struct {
	number, nonblank, squeeze bool
	ends, tabs, nonprint      bool
}

// catState is what cat carries from one line, and one file, to the next:
// the line number, whether output is at a line's start, whether the last
// line was blank, and a scratch buffer.
type catState struct {
	opts      catOptions
	line      int64
	midLine   bool
	prevBlank bool
	buf       []byte
}

// signedCount is a head or tail count: n, and the sign it was written with
// ('+', '-' or 0).
type signedCount struct {
	n    int64
	sign byte
}

// headOptions is what head prints: count lines (or bytes), or all but the
// last count when allButLast, and whether file headers are printed.
type headOptions struct {
	count      int64
	bytes      bool
	allButLast bool
	headers    bool
}

// tailOptions is what tail prints: the last count lines (or bytes), or
// from the count-th on when fromStart; and how it follows.
type tailOptions struct {
	count     int64
	bytes     bool
	fromStart bool
	headers   bool
	follow    bool
	retry     bool
}

// followed is one file tail -f watches: its name, the bytes already
// printed, and whether it was missing at the last poll.
type followed struct {
	name    string
	offset  int64
	missing bool
}

// follower is tail -f's polling loop over its files; last is the file whose
// data was printed last, so a header is printed when that changes.
type follower struct {
	s      *session
	opts   tailOptions
	files  []followed
	last   string
	headed bool
}

// countingReader counts what has been read through it.
type countingReader struct {
	r io.Reader
	n int64
}

// lineRing keeps the last max lines pushed into it, oldest first at head.
type lineRing struct {
	lines [][]byte
	head  int
	max   int64
}

// wcCounts is what wc counts in one input.
type wcCounts struct {
	lines, words, chars, bytes, maxWidth int64
}

// wcSelection is which counts wc prints, in GNU's order.
type wcSelection struct {
	lines, words, chars, bytes, maxWidth bool
}

// wcCounter counts runes as they come: the counts so far, whether inside a
// word, and the display width of the current line.
type wcCounter struct {
	c      wcCounts
	inWord bool
	col    int64
}

// nlOptions is how nl numbers: which lines, the format and width, the
// separator, the first number and the increment.
type nlOptions struct {
	selector  lineSelector
	format    string
	width     int
	separator string
	start     int64
	incr      int64
}

// allLines numbers every line (nl -b a).
type allLines struct{}

// nonEmptyLines numbers lines with any text (nl -b t).
type nonEmptyLines struct{}

// noLines numbers nothing (nl -b n).
type noLines struct{}

// matchingLines numbers lines matching a BRE (nl -b pBRE).
type matchingLines struct{ re *regexp.Regexp }

// teeSink is one output tee copies to; closer is nil for standard output.
type teeSink struct {
	name   string
	w      io.Writer
	closer io.Closer
}

// tabStops are expand's and unexpand's tab positions: every columns apart
// when every is set, otherwise the listed columns.
type tabStops struct {
	every int
	list  []int
}

// folder is fold's state: the options, the pending output line and its
// display column.
type folder struct {
	out    *bufio.Writer
	width  int
	spaces bool
	bytes  bool
	line   []byte
	col    int
}

// expander is expand's state: the column, and whether the line has had a
// non-blank (after which -i converts no more tabs).
type expander struct {
	out      *bufio.Writer
	stops    tabStops
	initial  bool
	col      int
	nonBlank bool
}

// unexpander is unexpand's state: the column, the blanks not yet written,
// whether those are one space that ended exactly at a tab stop (a tab only
// if more blanks follow), and whether blanks are still being converted.
type unexpander struct {
	out          *bufio.Writer
	stops        tabStops
	all          bool
	col          int
	pending      []byte
	singleAtStop bool
	converting   bool
}

// seqOptions are seq's switches.
type seqOptions struct {
	separator  string
	equalWidth bool
	format     string
}

// seqRange is seq's operands as numbers, and the text they were given as.
type seqRange struct {
	first, incr, last          float64
	firstArg, incrArg, lastArg string
}

// seqPrinter writes seq's numbers: the format, and whether one has been
// printed (the separator goes before every later one).
type seqPrinter struct {
	out     *bufio.Writer
	sep     string
	format  string
	printed bool
}

// countFlags are the options head and tail share: -n, -c, -q and -v.
type countFlags struct {
	lines, bytes   string
	quiet, verbose bool
}

// byteWindow holds the last keep bytes of a stream; what falls out of the
// window is spilled, a large piece at a time.
type byteWindow struct {
	buf  []byte
	keep int64
}

// wcReport is how wc prints a count line: which counts, their column
// width, and whether input names are printed.
type wcReport struct {
	sel   wcSelection
	width int
	named bool
}
