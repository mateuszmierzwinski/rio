package fields

import (
	"bufio"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// span is one field's place in a line: line[start:end].
type span struct{ start, end int }

// posRange is an inclusive, 1-based range of cut's LIST; hi is maxPos for
// an open "N-".
type posRange struct{ lo, hi int }

// keyFlags is how one sort key compares: its kind (0 for text, else the
// letter n, g, h, M or V) and the modifiers b, d, f, i and r.
type keyFlags struct {
	kind     byte
	reverse  bool
	fold     bool
	blanks   bool
	dict     bool
	nonprint bool
}

// sortKey is one -k POS1[,POS2]. endField 0 is "to the end of the line";
// endChar 0 is "to the end of the field".
type sortKey struct {
	startField, startChar int
	endField, endChar     int
	flags                 keyFlags
}

// checkMode is sort's -c (loud) or -C (quiet), or neither.
type checkMode int

const (
	checkNone checkMode = iota
	checkLoud
	checkQuiet
)

// sortOptions is what sort was asked for, checked and combined.
type sortOptions struct {
	global keyFlags
	keys   []sortKey
	unique bool
	stable bool
	check  checkMode
	output string
	tab    int // the -t byte; -1: a blank-to-non-blank transition separates fields
	delim  byte
}

// sortFlags is sort's options as read, before they are checked.
type sortFlags struct {
	order  map[byte]*bool
	keys   stringList
	tab    optString
	output optString
	unique bool
	stable bool
	check  bool
	quiet  bool
	zero   bool
}

// numParts is a number at the start of a sort key: its sign, its integer
// digits without leading zeros, its fraction without trailing zeros, and
// what follows it.
type numParts struct {
	neg     bool
	intPart string
	frac    string
	rest    string
}

// uniqOptions is what uniq was asked for.
type uniqOptions struct {
	count       bool
	dupOnly     bool
	allRepeated bool
	uniqOnly    bool
	ignoreCase  bool
	skipFields  int
	skipChars   int
	width       int // 0: the whole line
}

// uniqGroup is a run of equal lines: the first of them, its compared part
// and how many there were.
type uniqGroup struct {
	line, key string
	count     int
}

// cutOptions is what cut was asked for.
type cutOptions struct {
	ranges        []posRange
	fields        bool
	delim         string
	outDelim      string
	outDelimSet   bool
	onlyDelimited bool
}

// cutFlags is cut's options as read, before they are checked.
type cutFlags struct {
	bytes, chars, fields optString
	delim, outDelim      optString
	onlyDelimited        bool
	complement           bool
}

// setToken is one piece of a tr SET: literal characters (a range and a
// class expand to these), or a [c*] fill, whose character is chars[0].
type setToken struct {
	chars []byte
	fill  bool
	class string
}

// trOptions is tr's -d, -s, -c and -t.
type trOptions struct {
	del, squeeze, complement, truncate bool
}

// trTable is tr's work for every byte: delete it, translate it, squeeze
// repeats of it.
type trTable struct {
	del     [256]bool
	squeeze [256]bool
	xlat    [256]byte
}

// commOptions is what comm was asked for. hide[1..3] suppress a column.
type commOptions struct {
	hide       [4]bool
	delim      string
	checkOrder bool
}

// joinField is one -o item: file 0 is the join field, else FILE.FIELD.
type joinField struct{ file, field int }

// joinOptions is what join was asked for. Arrays are indexed by file, 1 or 2.
type joinOptions struct {
	field      [3]int
	tab        string // "": runs of blanks separate fields
	unpaired   [3]bool
	onlyUnpair bool
	format     []joinField
	empty      string
	ignoreCase bool
	checkOrder bool
}

// joinLine is one input line split into fields, with its join field.
type joinLine struct {
	fields []string
	key    string
}

// shufOptions is what shuf was asked for.
type shufOptions struct {
	echo     bool
	rangeArg optString
	count    optString
	repeat   bool
	output   string
	delim    byte
}

// listItems is shuf drawing from lines or arguments held in memory.
type listItems []string

// rangeItems is shuf -i LO-HI: n numbers from lo, never materialised.
type rangeItems struct{ lo, n uint64 }

// splitOptions is what split was asked for. lines and bytes are the size
// of a piece; exactly one is set.
type splitOptions struct {
	lines, bytes int64
	suffixLen    int
	autoSuffix   bool
	numeric      bool
	extra        string
	prefix       string
	input        string
}

// suffixGen names split's pieces: prefix, then the suffix spelled from idx
// in alphabet, then the additional suffix. With auto, the suffix widens
// when its first letter reaches the alphabet's last, as GNU's does.
type suffixGen struct {
	prefix   string
	alphabet string
	extra    string
	idx      []int
	auto     bool
	started  bool
}

// listChoice is one of cut's -b, -c and -f, and whether its LIST counts fields.
type listChoice struct {
	opt    *optString
	fields bool
}

// joinFlags is join's options as read, before they are checked.
type joinFlags struct {
	field1, field2, both optString
	tab, format          optString
	all, only            stringList
	empty                string
	ignoreCase, noCheck  bool
}

// fieldChoice is one of join's -1, -2 and -j, and the file it sets.
type fieldChoice struct {
	opt  *optString
	file int
}

// splitFlags is split's options as read, before they are checked.
type splitFlags struct {
	lines, bytes, suffixLen optString
	numeric                 bool
	extra                   string
}

// orderChecker notices the first line of one input that sorts before the
// line ahead of it.
type orderChecker struct {
	prev     string
	have     bool
	reported bool
}

// commRun is a comparison in progress: the two inputs and their order
// checks.
type commRun struct {
	o        commOptions
	env      *coreutils.Env
	w        *bufio.Writer
	src      [3]*recordSource
	order    [3]orderChecker
	line     [3]string
	ok       [3]bool
	unsorted bool
}

// joinSide is one input of join: its records, its join field, the line
// read ahead of the current group and its order check.
type joinSide struct {
	src      *recordSource
	field    int
	ahead    joinLine
	hasAhead bool
	order    orderChecker
}

// joinRun is a join in progress.
type joinRun struct {
	o        joinOptions
	env      *coreutils.Env
	w        *bufio.Writer
	side     [3]*joinSide
	group    [3][]joinLine
	unsorted bool
}

// splitter writes pieces in turn, each opened when its first byte comes
// (so empty input makes no file); it refuses to write over its input.
type splitter struct {
	env     *coreutils.Env
	names   *suffixGen
	cur     io.WriteCloser
	inFile  string
	written int64
}

// uniqRun is one input being folded: the run in progress and where the
// output goes.
type uniqRun struct {
	o    uniqOptions
	w    *bufio.Writer
	cur  uniqGroup
	have bool
}

// setParser reads a tr SET into its tokens.
type setParser struct {
	s      string
	i      int
	tokens []setToken
}

// sorter orders lines as sort's options ask: by each key in turn, then,
// unless -s or -u, by the whole line as GNU's last resort.
type sorter struct {
	o    sortOptions
	keys []sortKey
}

// recordSource reads one input's records (lines, or NUL-terminated with
// -z) one at a time, so a command streams instead of holding its input.
type recordSource struct {
	br    *bufio.Reader
	delim byte
	name  string
	count int // records read so far: the number of the last one
}

// sourceSet is several inputs open at once (paste, comm, join); every "-"
// shares the one standard-input source, as GNU's do.
type sourceSet struct {
	sources []*recordSource
	closers []io.Closer
}
