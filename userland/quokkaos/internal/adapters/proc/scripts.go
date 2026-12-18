package proc

import (
	"os"
	"os/exec"
	"path/filepath"
	"syscall"
	"time"
)

// ScriptRunner runs `openrc-run <init.d>/<name> <command>` for init and
// implements boot.Runner. Like Launcher it never calls cmd.Wait: the one
// reaper collects the exit. A command that outlives Timeout is killed (its
// process group) and counts as failed.
type ScriptRunner struct {
	OpenrcRun string
	Root      string // the file-system root openrc-run is told about ("" or / is the real one)
	InitD     string
	Env       []string
	Out       *os.File
	Timeout   time.Duration
	Reap      *Reaper
	Log       func(string, ...any)
	Level     func() string // the runlevel scripts see as RC_RUNLEVEL
}

// Run runs the command and returns its exit status (255 when it could not
// run or was killed for taking too long).
func (r ScriptRunner) Run(name, command string) int {
	cmd := exec.Command(r.OpenrcRun, r.argv(name, command)...) // #nosec G204 -- a validated service name under init.d
	cmd.Env, cmd.Stdout, cmd.Stderr = r.Env, r.Out, r.Out
	if r.Level != nil {
		cmd.Env = append(append([]string(nil), r.Env...), "RC_RUNLEVEL="+r.Level())
	}
	cmd.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	if err := cmd.Start(); err != nil {
		r.Log("init: %s %s: %v", name, command, err)
		return 255
	}
	exits := r.Reap.Expect(cmd.Process.Pid)
	select {
	case st := <-exits:
		if st.Signalled {
			return 128 + st.Signal
		}
		return st.Code
	case <-time.After(r.Timeout):
		r.Log("init: %s %s took longer than %v; killing it", name, command, r.Timeout)
		_ = syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL)
		<-exits
		return 255
	}
}

// argv is openrc-run's arguments: the root when it is not /, the script
// and the command.
func (r ScriptRunner) argv(name, command string) []string {
	args := []string{filepath.Join(r.InitD, name), command}
	if r.Root != "" && r.Root != "/" {
		args = append([]string{"-root", r.Root}, args...)
	}
	return args
}
