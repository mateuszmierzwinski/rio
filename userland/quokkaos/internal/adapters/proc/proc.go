// Package proc starts and supervises real processes.
//
// The only place in QuokkaOS that forks. It is deliberately thin: everything
// about *whether* and *when* to start a service is decided in pure code, and
// this does nothing but carry that decision to the kernel.
package proc

import (
	"os"
	"os/exec"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/initd"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/supervise"
)

// Launcher implements initd.Launcher.
type Launcher struct {
	// Log says what could not be done, once, rather than failing a start.
	Log func(string, ...any)
	// Reap is the one place this process waits for children. **Required**:
	// without it `exec.Cmd.Wait` and PID 1's orphan collection race for
	// every exit, and the loser waits for a status the winner already took.
	Reap *Reaper
}

// Start forks and executes a service.
func (l Launcher) Start(spec initd.Spec) (initd.Process, error) {
	cmd := exec.Command(spec.Argv[0], spec.Argv[1:]...)
	cmd.Env, cmd.Dir = spec.Env, spec.Dir
	cmd.Stdout, cmd.Stderr = spec.Stdout, spec.Stderr
	/* **A process group of its own**, so stopping a service stops what it
	 * started. Without it, a service that forks a helper leaves the helper
	 * running and reparented to init, and the next start finds its port
	 * taken by its own predecessor. */
	cmd.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	if err := applyUser(cmd, spec.User); err != nil {
		return nil, err
	}
	if err := cmd.Start(); err != nil {
		return nil, err
	}
	/* **The interest is registered before the exit can be delivered**, and
	 * `Start` has already happened — which is a window, and a small one
	 * worth naming: a child that exits in it is counted as an orphan and
	 * its waiter waits for an exit that has gone. `Expect` cannot be called
	 * before `Start` because the pid does not exist yet, so the window is
	 * closed the only way it can be: the reaper keeps an exit for a pid
	 * nobody has claimed *yet* rather than discarding it. */
	pid := cmd.Process.Pid
	exits := l.Reap.Expect(pid)
	return &process{cmd: cmd, pid: pid, exits: exits}, nil
}

// process is one running service.
type process struct {
	cmd   *exec.Cmd
	pid   int
	exits <-chan Status
}

// PID is the process id.
func (p *process) PID() int { return p.pid }

// Wait blocks until the process exits and classifies how.
//
// **A signalled exit is distinguished from a non-zero one**, because
// supervision treats them differently: a service killed by its own stop
// sequence did what it was told, where one that exited 1 has failed.
// Wait takes the exit from the central reaper.
//
// **Not `cmd.Wait`.** That waits on the pid itself, which competes with PID
// 1's orphan collection for the same exit — and the loser blocks for a
// status the winner already took. Everything waits through one reaper now,
// and this reads its own child's result from the channel it registered.
func (p *process) Wait() supervise.Exit {
	status := <-p.exits
	return supervise.Exit{Code: status.Code, Signalled: status.Signalled, At: time.Now()}
}

// Terminate asks the whole process group to stop.
func (p *process) Terminate() error { return p.signal(syscall.SIGTERM) }

// Kill insists.
func (p *process) Kill() error { return p.signal(syscall.SIGKILL) }

// signal sends to the group, falling back to the process.
//
// The group first, because a service's children are what a stop is usually
// trying to reach. The negative pid is the group; if the kernel's signal
// support does not reach a group, the process alone is better than nothing —
// which is the degradation the task asked for rather than a hang.
func (p *process) signal(sig syscall.Signal) error {
	if p.cmd.Process == nil {
		return nil
	}
	if err := syscall.Kill(-p.cmd.Process.Pid, sig); err == nil {
		return nil
	}
	return p.cmd.Process.Signal(sig)
}

// ReapOrphans collects children that were reparented to init.
//
// **PID 1's other duty.** A process whose parent died is reparented here,
// and nothing in the supervisor is waiting for it — so without this it
// becomes a zombie that never goes away. It is a loop rather than a one-shot
// because several can be waiting at once, and it must never block: WNOHANG
// returns zero when there is nothing, which is the ordinary case.
func ReapOrphans() int {
	collected := 0
	for {
		var status syscall.WaitStatus
		pid, err := syscall.Wait4(-1, &status, syscall.WNOHANG, nil)
		if err != nil || pid <= 0 {
			return collected
		}
		collected++
	}
}

// Hostname is read for init's own log line, best effort.
func Hostname() string {
	name, err := os.Hostname()
	if err != nil {
		return "quokka"
	}
	return name
}
