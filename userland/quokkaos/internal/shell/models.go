package shell

import (
	"io"
	"os"
	"sync"
	"sync/atomic"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// Config is how a shell starts.
type Config struct {
	Dir         string
	Environ     []string // KEY=VALUE, all exported
	Stdin       io.Reader
	Name        string   // $0, and the prefix of error messages
	Args        []string // $1 …
	Interactive bool
	Procs       port.ProcessRunner
	FS          port.FileSystem
	Signals     port.SignalSource
	Limits      Limits
	// Terminal is the interactive shell's terminal; set, the shell edits
	// its own command lines (history, TAB completion) and ^C abandons the
	// command running instead of ending the shell. nil reads plain lines.
	Terminal port.Terminal
	// Builtins replaces the built-in command table; nil is the full one.
	// The fuzzer passes a table without the commands that touch files.
	Builtins map[string]Builtin
}

// Limits bound what one script can make the shell do, so hostile input
// fails cleanly instead of exhausting the machine. Zero fields take the
// defaults in DefaultLimits.
type Limits struct {
	MaxDepth  int   // nested function calls, eval, `.`, substitutions and subshells
	MaxValue  int   // bytes in one expanded word, variable or substitution output
	MaxFields int   // fields one word may expand to
	MaxSteps  int64 // commands one shell and its subshells may run; 0 is unlimited
}

// DefaultLimits are generous for scripts and still finite.
var DefaultLimits = Limits{MaxDepth: 1000, MaxValue: 64 << 20, MaxFields: 1 << 20}

// options are the `set` flags, by letter.
type options map[byte]bool

// The option letters.
const (
	optErrexit   byte = 'e'
	optNounset   byte = 'u'
	optXtrace    byte = 'x'
	optNoglob    byte = 'f'
	optAllexport byte = 'a'
	optNoclobber byte = 'C'
	optVerbose   byte = 'v'
	optNoexec    byte = 'n'
)

// optionNames are the `set -o` names of the option letters.
var optionNames = map[string]byte{
	"errexit": optErrexit, "nounset": optNounset, "xtrace": optXtrace, "noglob": optNoglob,
	"allexport": optAllexport, "noclobber": optNoclobber, "verbose": optVerbose, "noexec": optNoexec,
}

// variable is one shell variable. A declared-but-unset variable (`export X`
// before X has a value, `local X`) has set false.
type variable struct {
	value    string
	set      bool
	exported bool
	readonly bool
}

// frame is one scope of variables a function call (or a command's prefix
// assignments) shadowed: the previous variable by name, nil when absent.
type frame struct {
	saved map[string]*variable
}

// fdEntry is one open file descriptor of the shell. file is the OS file
// behind it, handed to programs as is; without one, programs get a pipe
// copied to or from r and w.
type fdEntry struct {
	r    io.Reader
	w    io.Writer
	file *os.File
}

// maxFds is how many descriptors (0 to 9) redirections can name.
const maxFds = 10

// fdTable is the shell's descriptors by number; nil is closed.
type fdTable [maxFds]*fdEntry

// runState is shared by a shell and every subshell it starts.
type runState struct {
	steps  atomic.Int64
	pid    int
	nextID atomic.Int64 // synthetic process ids of in-process jobs
}

// job is one background job. stop ends it with a status (kill).
type job struct {
	pid    int
	done   chan struct{}
	status int
	stop   func(status int)
}

// jobTable is a shell's background jobs by pid.
type jobTable struct {
	mu   sync.Mutex // protects jobs
	jobs map[int]*job
}

// trapTable is a shell's traps: the command by condition name ("EXIT",
// "INT" …), "" for an ignored signal.
type trapTable struct {
	handlers map[string]string
	pending  chan os.Signal
}

// getoptsState is where getopts is within a cluster of option letters.
type getoptsState struct {
	optind int // the OPTIND the position belongs to
	pos    int // byte offset in that argument
}

// rawField is one field being built during expansion: its pieces. A quoted
// piece, even an empty one, makes the field survive being empty.
type rawField struct {
	segs []segment
}

// segment is a piece of a field: quoted text is neither split nor globbed;
// splittable text came from an unquoted expansion.
type segment struct {
	text       string
	quoted     bool
	splittable bool
}

// field is an expanded field: its text, the same as a pattern (quoted bytes
// escaped), and whether the pattern has unquoted metacharacters to glob.
type field struct {
	value   string
	pattern string
	glob    bool
}

// assignment is NAME=value after expansion.
type assignment struct {
	name, value string
}

// paramRef is a parameter expansion and the parameter's current value.
type paramRef struct {
	exp   *syntax.ParamExp
	value string
	set   bool
}

// redirRef is a redirection being performed: which descriptor, and the
// expanded target word.
type redirRef struct {
	r      *syntax.Redirect
	fd     int
	target string
}

// readChar is one byte `read` took, and whether a backslash quoted it.
type readChar struct {
	c       byte
	escaped bool
}

// sourceOrigin is where source text run by the shell came from: the
// script itself (the zero value), or eval, whose lines are numbered from
// the line the eval is on.
type sourceOrigin struct {
	name string
	line int
}

// textOptions is what head and tail were asked for. count is lines, or bytes
// when bytes is set; fromStart is tail's +N (output starts at line or byte
// N); follow is tail -f; headers is whether each file gets its
// "==> name <==" line (several files, or -v, and never with -q).
type textOptions struct {
	count     int64
	bytes     bool
	fromStart bool
	follow    bool
	headers   bool
	files     []string
}
