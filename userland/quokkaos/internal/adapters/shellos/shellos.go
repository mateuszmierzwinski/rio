// Package shellos is the operating-system side of the shell's ports
// (internal/shell/port): programs started with os/exec, files through os,
// signals through os/signal. It decides nothing; the shell does.
package shellos

import (
	"errors"
	"io/fs"
	"os"
	"os/exec"
	"os/signal"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// Procs starts programs. It implements port.ProcessRunner.
type Procs struct{}

// etxtbsyRetries is how often a start that failed with ETXTBSY is tried
// again, etxtbsyPause apart.
const (
	etxtbsyRetries = 20
	etxtbsyPause   = 5 * time.Millisecond
)

// Start starts a program; cancelling spec.Ctx sends it SIGTERM.
func (Procs) Start(spec port.ProcSpec) (port.Process, error) {
	cmd, err := startRetrying(spec)
	if err != nil {
		return nil, err
	}
	p := &process{cmd: cmd, done: make(chan struct{})}
	if spec.Ctx != nil {
		go p.terminateOn(spec.Ctx.Done())
	}
	return p, nil
}

// startRetrying starts the program, retrying while exec(2) says the file
// is busy: a script written moments ago can still be open for writing in a
// child some other goroutine forked and has not yet exec'd (Go issue 22315).
func startRetrying(spec port.ProcSpec) (*exec.Cmd, error) {
	for attempt := 0; ; attempt++ {
		cmd := exec.Command(spec.Path) // #nosec G204 -- running what the user's script names is the shell's job
		cmd.Args, cmd.Env, cmd.Dir = spec.Args, spec.Env, spec.Dir
		cmd.Stdin, cmd.Stdout, cmd.Stderr = spec.Stdin, spec.Stdout, spec.Stderr
		err := cmd.Start()
		if !errors.Is(err, syscall.ETXTBSY) || attempt == etxtbsyRetries {
			return cmd, err
		}
		time.Sleep(etxtbsyPause)
	}
}

// Exec replaces this process with the program.
func (Procs) Exec(spec port.ProcSpec) error {
	if spec.Dir != "" {
		if err := os.Chdir(spec.Dir); err != nil {
			return err
		}
	}
	return syscall.Exec(spec.Path, spec.Args, spec.Env) // #nosec G204 -- exec is the user's request
}

// Signal sends a signal to a process (or, negative, a process group).
func (Procs) Signal(pid int, sig syscall.Signal) error { return syscall.Kill(pid, sig) }

// Pid is this process's id.
func (Procs) Pid() int { return os.Getpid() }

// Pipe is os.Pipe.
func (Procs) Pipe() (*os.File, *os.File, error) { return os.Pipe() }

// process is one started program.
type process struct {
	cmd  *exec.Cmd
	done chan struct{}
}

func (p *process) Pid() int { return p.cmd.Process.Pid }

// Wait waits for the program and returns its status: the exit code, or
// 128 plus the signal that ended it.
func (p *process) Wait() int {
	err := p.cmd.Wait()
	close(p.done)
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		if ws, ok := exit.Sys().(syscall.WaitStatus); ok && ws.Signaled() {
			return 128 + int(ws.Signal())
		}
		return exit.ExitCode()
	}
	if err != nil {
		return 126
	}
	return 0
}

// terminateOn sends SIGTERM when cancel closes before the program ends. It
// is the program's watcher goroutine: it ends when either channel closes,
// and Wait closing done is what guarantees that.
func (p *process) terminateOn(cancel <-chan struct{}) {
	select {
	case <-cancel:
		_ = p.cmd.Process.Signal(syscall.SIGTERM)
	case <-p.done:
	}
}

// FS is the file system. It implements port.FileSystem.
type FS struct{}

// Open opens a file.
func (FS) Open(path string, flag int, perm fs.FileMode) (port.File, error) {
	return os.OpenFile(path, flag, perm) // #nosec G304 -- the user's own redirection, in their own shell
}

// Stat is os.Stat.
func (FS) Stat(path string) (fs.FileInfo, error) { return os.Stat(path) }

// Lstat is os.Lstat.
func (FS) Lstat(path string) (fs.FileInfo, error) { return os.Lstat(path) }

// ReadDir is os.ReadDir.
func (FS) ReadDir(path string) ([]fs.DirEntry, error) { return os.ReadDir(path) }

// ReadFile is os.ReadFile.
func (FS) ReadFile(path string) ([]byte, error) {
	return os.ReadFile(path) // #nosec G304 -- a script the user runs
}

// Access reports what the caller may do with a file, from its mode bits.
func (FS) Access(path string, mode uint32) bool { return access(path, mode) }

// Signals is os/signal. It implements port.SignalSource.
type Signals struct{}

// Notify is signal.Notify.
func (Signals) Notify(c chan<- os.Signal, sig ...os.Signal) { signal.Notify(c, sig...) }

// Ignore is signal.Ignore.
func (Signals) Ignore(sig ...os.Signal) { signal.Ignore(sig...) }

// Reset is signal.Reset.
func (Signals) Reset(sig ...os.Signal) { signal.Reset(sig...) }
