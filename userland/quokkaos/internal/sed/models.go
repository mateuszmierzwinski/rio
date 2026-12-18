package sed

import "regexp"

// options is what sed was asked for on its command line.
type options struct {
	quiet          bool // -n, or #n on the script's first line
	extended       bool // -E/-r: ERE rather than BRE
	inPlace        bool // -i
	suffix         string
	separate       bool // -s (and -i): each file its own stream
	nullData       bool // -z: lines end in NUL
	unbuffered     bool // -u
	posix          bool // --posix: accepted, GNU extensions stay on
	sandbox        bool // --sandbox: r, R, w and W refused
	followSymlinks bool // --follow-symlinks: -i edits a link's target
	lineLen        int  // -l: the l command's wrap width
	sources        []scriptSource
}

// scriptSource is one -e expression or -f file, in command-line order.
type scriptSource struct {
	text   string
	isFile bool
}

// chunk is where one source starts in the joined script, for locating an
// error the way GNU words it ("-e expression #2, char 5", "file x line 3").
type chunk struct {
	start int
	expr  int    // the -e expression's number; 0 for a file
	file  string // the -f file's name
}

// addrKind is what an address tests.
type addrKind int

// The address kinds. addrPlus and addrTilde only end a range.
const (
	addrLine  addrKind = iota // N
	addrLast                  // $
	addrRegex                 // /RE/
	addrStep                  // first~step
	addrZero                  // 0, only as 0,/RE/
	addrPlus                  // addr1,+N
	addrTilde                 // addr1,~N
)

// address is one address of a command. re is nil for an empty regex, which
// reuses the last one used.
type address struct {
	kind addrKind
	n    int // the line, first or N
	step int
	re   *regexp.Regexp
}

// rangeState is where a two-address command stands.
type rangeState int

// The range states.
const (
	rangeIdle rangeState = iota
	rangeActive
)

// command is one parsed command with its addresses and arguments.
type command struct {
	a1, a2   *address
	negate   bool
	name     byte
	text     string // a i c's text, a label, or a file name
	num      int    // q Q's exit status, l's width
	hasNum   bool
	jump     int // b t T's target, { 's matching }
	sub      *substitution
	ytab     map[rune]rune
	state    rangeState
	rangeEnd int
}

// substitution is an s command's regex, replacement and flags.
type substitution struct {
	re        *regexp.Regexp // nil: the last regex used
	repl      []replPart
	maxRef    int
	global    bool
	print     bool
	nth       int
	icase     bool
	multiline bool
	wfile     string
	hasNth    bool
}

// replKind is what one piece of a replacement is.
type replKind int

// The replacement pieces.
const (
	replLiteral replKind = iota
	replGroup            // & or \1..\9
	replCase             // \U \L \u \l \E
)

// replPart is one piece of an s command's replacement.
type replPart struct {
	kind  replKind
	text  string
	group int
	op    byte
}

// caseBuilder writes a replacement applying GNU's case conversions: mode
// (\U, \L) lasts until \E, once (\u, \l) applies to the next character.
type caseBuilder struct {
	out  []byte
	mode byte
	once byte
}

// program is a parsed script: its commands, the files its w commands
// write, and whether its first line was #n.
type program struct {
	cmds   []*command
	wfiles []string
	quiet  bool
}

// lineRec is one input line: its text without the terminator, whether it
// had one, and the file it came from ("-" for standard input).
type lineRec struct {
	text string
	nl   bool
	file string
}

// appendItem is output queued for the end of the cycle: a, r and R.
type appendItem struct {
	text   string
	file   string
	isFile bool
}

// action is how a command leaves the cycle.
type action int

// The actions.
const (
	actNext    action = iota // the next command
	actEnd                   // end of script: autoprint, then the next cycle
	actDelete                // d: the next cycle, no autoprint
	actRestart               // D: the next cycle on what is left, no read
	actQuit                  // q, n/N at the end: autoprint and stop
	actQuitNow               // Q: stop without printing
	actFail                  // a run-time error: stop
)

// cycleEnd is what ending a cycle with an action does.
type cycleEnd struct {
	autoprint bool
	appends   bool
	restart   bool
	stop      bool
}
