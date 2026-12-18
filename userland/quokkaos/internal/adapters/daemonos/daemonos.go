// Package daemonos is the OS side of internal/daemon's ports: programs
// started with os/exec (detached in a session of their own, identity
// dropped), signals, pidfiles that never follow a link, and the clock.
package daemonos

import (
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/proc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/daemon"
)

// byNameDir is minikern's directory of processes by program name.
const byNameDir = "/proc/ps/by-name"

// maxPid bounds a pid read from a file (Linux's pid_max is at most 2^22).
const maxPid = 1 << 22

// errBadPidfile is a pidfile that is a link, not a file, or holds no pid.
var errBadPidfile = daemon.ErrBadPidfile

// Procs implements daemon.Processes.
type Procs struct{}

// Run starts a program and waits for it.
func (Procs) Run(spec daemon.Spec) (int, error) {
	cmd, err := command(spec, false)
	if err != nil {
		return 0, err
	}
	err = cmd.Run()
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		return exit.ExitCode(), nil
	}
	return 0, err
}

// StartDetached starts a program in its own session and lets it go: when
// this process exits, the program is adopted by init.
func (Procs) StartDetached(spec daemon.Spec) (int, error) {
	cmd, err := command(spec, true)
	if err != nil {
		return 0, err
	}
	if err := cmd.Start(); err != nil {
		return 0, err
	}
	pid := cmd.Process.Pid
	return pid, cmd.Process.Release()
}

// command builds the exec.Cmd for a spec: identity, directory, session,
// umask. Output not redirected goes to /dev/null.
func command(spec daemon.Spec, detach bool) (*exec.Cmd, error) {
	cmd := exec.Command(spec.Argv[0], spec.Argv[1:]...) // #nosec G204 -- the program the service script names
	cmd.Env, cmd.Dir, cmd.Stdout, cmd.Stderr = spec.Env, spec.Dir, spec.Stdout, spec.Stderr
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: detach}
	if spec.User != "" {
		cred, err := proc.Credential(spec.User)
		if err != nil {
			return nil, err
		}
		cmd.SysProcAttr.Credential = cred
	}
	if spec.Umask >= 0 {
		syscall.Umask(spec.Umask) // the child inherits it; a kernel without umask(2) ignores it
	}
	return cmd, nil
}

// Signal sends sig to pid.
func (Procs) Signal(pid int, sig syscall.Signal) error { return syscall.Kill(pid, sig) }

// ByName is the pids minikern lists for a program name; none elsewhere.
func (Procs) ByName(name string) []int {
	entries, err := os.ReadDir(filepath.Join(byNameDir, filepath.Base(name)))
	if err != nil {
		return nil
	}
	var pids []int
	for _, e := range entries {
		if pid, err := strconv.Atoi(e.Name()); err == nil && pid > 1 {
			pids = append(pids, pid)
		}
	}
	return pids
}

// Pids implements daemon.Pidfiles.
type Pids struct{}

// Read reads a pidfile: a regular file, never through a link, holding a
// pid above 1 — so a planted file cannot aim a signal at init or, with
// -1, at every process.
func (Pids) Read(p string) (int, error) {
	fi, err := os.Lstat(p)
	if err != nil {
		return 0, err
	}
	if !fi.Mode().IsRegular() {
		return 0, errBadPidfile
	}
	data, err := os.ReadFile(p) // #nosec G304 -- a pidfile the service script names, checked above
	if err != nil {
		return 0, err
	}
	pid, err := strconv.Atoi(strings.TrimSpace(string(data)))
	if err != nil || pid <= 1 || pid >= maxPid {
		return 0, errBadPidfile
	}
	return pid, nil
}

// Write replaces a pidfile without following a link planted at its path.
func (Pids) Write(p string, pid int) error {
	if fi, err := os.Lstat(p); err == nil && !fi.Mode().IsRegular() {
		return errBadPidfile
	}
	_ = os.Remove(p)
	f, err := os.OpenFile(p, os.O_WRONLY|os.O_CREATE|os.O_EXCL|syscall.O_NOFOLLOW, 0o644) // #nosec G302 G304 -- a pidfile is world-readable by convention
	if err != nil {
		return err
	}
	if _, err := f.WriteString(strconv.Itoa(pid) + "\n"); err != nil {
		_ = f.Close()
		return err
	}
	return f.Close()
}

// Remove removes a pidfile (a missing one is not an error).
func (Pids) Remove(p string) error {
	if err := os.Remove(p); err != nil && !os.IsNotExist(err) {
		return err
	}
	return nil
}

// Clock is the wall clock.
type Clock struct{}

// Now is time.Now.
func (Clock) Now() time.Time { return time.Now() }

// Sleep is time.Sleep.
func (Clock) Sleep(d time.Duration) { time.Sleep(d) }
