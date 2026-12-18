package shell

import (
	"errors"
	"io/fs"
	"os"
	"strings"
	"sync"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// noSignals is a SignalSource that touches nothing: tests must not change
// the test process's own signal handling.
type noSignals struct{}

func (noSignals) Notify(chan<- os.Signal, ...os.Signal) {}
func (noSignals) Ignore(...os.Signal)                   {}
func (noSignals) Reset(...os.Signal)                    {}

// lockedBuilder is a strings.Builder safe for a background job writing
// while the foreground does.
type lockedBuilder struct {
	mu sync.Mutex // protects b
	b  strings.Builder
}

func (l *lockedBuilder) Write(p []byte) (int, error) {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.b.Write(p)
}

func (l *lockedBuilder) String() string {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.b.String()
}

// errNoOS is what the sandbox answers to everything that would reach the OS.
var errNoOS = errors.New("sandbox: no operating system")

// sandboxProcs runs no program and signals nothing: the fuzzer's port.
type sandboxProcs struct{}

func (sandboxProcs) Start(port.ProcSpec) (port.Process, error) { return nil, syscall.ENOENT }
func (sandboxProcs) Exec(port.ProcSpec) error                  { return errNoOS }
func (sandboxProcs) Signal(int, syscall.Signal) error          { return syscall.ESRCH }
func (sandboxProcs) Pid() int                                  { return 4242 }
func (sandboxProcs) Pipe() (*os.File, *os.File, error)         { return os.Pipe() }

// sandboxFS has no files at all; /dev/null opens as a sink.
type sandboxFS struct{}

func (sandboxFS) Open(path string, _ int, _ fs.FileMode) (port.File, error) {
	if path == "/dev/null" {
		return nullFile{}, nil
	}
	return nil, &fs.PathError{Op: "open", Path: path, Err: syscall.ENOENT}
}
func (sandboxFS) Stat(p string) (fs.FileInfo, error) {
	return nil, &fs.PathError{Op: "stat", Path: p, Err: syscall.ENOENT}
}
func (sandboxFS) Lstat(p string) (fs.FileInfo, error) {
	return nil, &fs.PathError{Op: "lstat", Path: p, Err: syscall.ENOENT}
}
func (sandboxFS) ReadDir(p string) ([]fs.DirEntry, error) {
	return nil, &fs.PathError{Op: "readdir", Path: p, Err: syscall.ENOENT}
}
func (sandboxFS) ReadFile(p string) ([]byte, error) {
	return nil, &fs.PathError{Op: "read", Path: p, Err: syscall.ENOENT}
}
func (sandboxFS) Access(string, uint32) bool { return false }

// nullFile is /dev/null.
type nullFile struct{}

func (nullFile) Read([]byte) (int, error)    { return 0, nil }
func (nullFile) Write(p []byte) (int, error) { return len(p), nil }
func (nullFile) Close() error                { return nil }
