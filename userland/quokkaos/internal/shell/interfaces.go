// Package shell is QuokkaOS's command interpreter: a POSIX shell (XCU
// chapter 2) able to run OpenRC-style init scripts, and the board's login
// shell. Source is read by internal/shell/syntax; this package expands words
// (expand*.go), runs commands (exec*.go) and provides the built-ins
// (builtins*.go). Because the system has no coreutils, the file commands a
// rescue session needs are built in as well.
//
// Nothing here forks. Subshells, command substitutions, pipeline elements
// and background jobs run in-process on a copy of the shell state; only
// external programs are processes, started through port.ProcessRunner.
package shell

import (
	"io"
	"io/fs"
)

// Builtin is one built-in command.
type Builtin interface {
	// Run executes the command with its arguments (args[0] is its name) and
	// returns its exit status.
	Run(s *Shell, args []string, out, errOut io.Writer) int
	// Help is the one-line description `help` prints.
	Help() string
}

// flowBuiltin is a built-in that can change where the shell goes next —
// leave a loop or a function, end the shell, run code in it — and so
// returns that as an error alongside its status.
type flowBuiltin interface {
	Builtin
	Flow(s *Shell, args []string, out, errOut io.Writer) (int, error)
}

// paramHandler is one form of parameter expansion, ${x…}.
type paramHandler interface {
	expand(e *expander, p paramRef) error
}

// redirHandler performs one kind of redirection.
type redirHandler interface {
	apply(s *Shell, r redirRef) (*fdEntry, io.Closer, error)
}

// regularFile is an open file tail can read from its end: an *os.File,
// whose Stat says whether it is a regular file rather than a pipe.
type regularFile interface {
	io.ReaderAt
	Stat() (fs.FileInfo, error)
}
