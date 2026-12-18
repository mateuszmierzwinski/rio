package sysinfo

import "math/big"

// envOptions are env's options, its NAME=VALUE assignments and the
// command to run.
type envOptions struct {
	ignore  bool     // -i: start from an empty environment
	null    bool     // -0: end each printed entry with NUL
	unset   []string // -u NAME
	assigns []string // NAME=VALUE
	command []string // COMMAND [ARG]…
}

// hostnameOptions are hostname's -s -d -f and -F FILE.
type hostnameOptions struct {
	short, domain, full bool
	file                string
}

// idOptions are id's -u -g -G -n -r -z.
type idOptions struct {
	user, group, groups bool
	names, real, zero   bool
}

// identity is whose ids id prints: the process's, or a USER's.
type identity struct {
	uid, gid, euid, egid int
	groups               []int // supplementary, as getgroups or /etc/group give them
}

// boolFlag is a boolean option with a short and a long name, and the
// field it sets.
type boolFlag struct {
	v           *bool
	short, long string
}

// idKind says whether an id is a user's or a group's.
type idKind int

// The kinds of id.
const (
	userID idKind = iota
	groupID
)

// String is the kind as id's messages name it.
func (k idKind) String() string {
	if k == userID {
		return "user"
	}
	return "group"
}

// signalInfo is one signal: its number, its name without SIG and what
// strsignal(3) calls it.
type signalInfo struct {
	num  int
	name string
	desc string
}

// killOptions are kill's options and operands.
type killOptions struct {
	sig      int  // the signal to send; SIGTERM by default
	sigGiven bool // -s, -n or -SIG was given
	list     bool // -l
	table    bool // -L or -t
	operands []string
	explicit int // operands from this index on followed --
}

// exprValue is one of expr's values: an integer (num set, of any size) or
// a string.
type exprValue struct {
	str string
	num *big.Int
}

// exprParser evaluates expr's arguments by recursive descent; depth is
// how deeply parentheses and prefix keywords nest at pos.
type exprParser struct {
	args  []string
	pos   int
	depth int
}

// compareOp is one of expr's comparisons: which outcomes of comparing the
// left side with the right make it true.
type compareOp struct{ less, equal, greater bool }

// The prefix keywords of expr, each taking its operands from the parser.
type (
	plusKeyword   struct{}
	lengthKeyword struct{}
	matchKeyword  struct{}
	substrKeyword struct{}
	indexKeyword  struct{}
)

// dateUnit is how far one unit of a relative date item moves: calendar
// years, months and days, then seconds of absolute time.
type dateUnit struct {
	years, months, days int
	secs                int64
}

// dateOptions are date's options and operands.
type dateOptions struct {
	utc        bool   // -u
	rfcEmail   bool   // -R
	iso        string // -I's precision ("" when not given)
	rfc3339    string // --rfc-3339's
	date       string // -d
	dateGiven  bool   // -d was given, even as ""
	set        string // -s
	reference  string // -r
	format     string // +FORMAT, without the +
	hasFormat  bool
	setOperand string // MMDDhhmm[[CC]YY][.ss]
}

// clockTime is a time of day read from a date string.
type clockTime struct {
	hour, min, sec, nsec int
}
