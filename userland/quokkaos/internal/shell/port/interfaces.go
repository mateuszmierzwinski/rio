// Package port is the shell's boundary with the operating system: the
// interfaces the interpreter starts programs, opens files and receives
// signals through. The evaluator depends on these alone, so it runs in unit
// tests and under the fuzzer with no process, file or signal ever touched;
// internal/adapters/shellos is the implementation the real shell is wired to.
package port

import (
	"io"
	"io/fs"
	"os"
	"syscall"
)

// ProcessRunner starts and signals programs.
type ProcessRunner interface {
	// Start starts a program and returns once it is running.
	Start(spec ProcSpec) (Process, error)
	// Exec replaces the shell's own process with the program. It returns
	// only when that could not be done.
	Exec(spec ProcSpec) error
	// Signal sends sig to the process pid.
	Signal(pid int, sig syscall.Signal) error
	// Pid is the shell's own process id ($$).
	Pid() int
	// Pipe makes a connected pair of files, read end first.
	Pipe() (*os.File, *os.File, error)
}

// Process is one started program.
type Process interface {
	// Pid is its process id.
	Pid() int
	// Wait waits for it to end and returns its exit status: the code it
	// exited with, or 128 plus the signal that ended it.
	Wait() int
}

// File is an open file. An *os.File is one, and is handed to programs as is.
type File interface {
	io.Reader
	io.Writer
	io.Closer
}

// FileSystem is the file access the evaluator itself needs: redirections,
// pathname expansion, `cd`, `test`, `.` and the PATH search.
type FileSystem interface {
	// Open opens a file with os.OpenFile's flags and permissions.
	Open(path string, flag int, perm fs.FileMode) (File, error)
	// Stat follows symbolic links; Lstat does not.
	Stat(path string) (fs.FileInfo, error)
	Lstat(path string) (fs.FileInfo, error)
	// ReadDir lists a directory.
	ReadDir(path string) ([]fs.DirEntry, error)
	// ReadFile reads a whole file.
	ReadFile(path string) ([]byte, error)
	// Access reports whether the shell's user may read (4), write (2) or
	// execute (1) the file, as access(2) would.
	Access(path string, mode uint32) bool
}

// SignalSource delivers signals to `trap` handlers and changes their
// disposition, as os/signal does for the process.
type SignalSource interface {
	Notify(c chan<- os.Signal, sig ...os.Signal)
	Ignore(sig ...os.Signal)
	Reset(sig ...os.Signal)
}

// Terminal is an interactive shell's terminal, switched between key-at-a-
// time input for the line editor and line input for the commands it runs.
type Terminal interface {
	// Raw is key-at-a-time: no ICANON, ECHO or ISIG.
	Raw() error
	// Cooked is the mode the shell started in, for a command to run, with
	// the suspend key off: the shell has no job control to resume a job ^Z
	// would stop, and would wait for it for ever.
	Cooked() error
	// Restore gives back the mode the shell started in.
	Restore() error
	// Columns is the terminal's width (80 when it cannot be read).
	Columns() int
}
