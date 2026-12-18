package daemon

import (
	"io"
	"path/filepath"
	"syscall"
	"time"
)

// pollEvery is how often a stop checks whether the process has gone.
const pollEvery = 100 * time.Millisecond

// SSD is start-stop-daemon.
type SSD struct {
	Procs Processes
	Pids  Pidfiles
	Clock Clock
	Files Appender
	Log   func(format string, args ...any)
}

// Start starts the program: in the foreground (its status is the result),
// or detached with --background, writing its pid with --make-pidfile.
// A program whose pidfile names a live process is not started again.
func (d SSD) Start(o SSDOptions) int {
	if err := checkStart(o); err != nil {
		d.say("%v", err)
		return ExitUsage
	}
	if pid, ok := d.livePid(o.Pidfile); ok {
		d.say("%s is %v (pid %d)", o.Exec, ErrAlreadyRuns, pid)
		return ExitRunning
	}
	spec, closers, err := d.spec(o)
	defer closeAll(closers)
	if err != nil {
		d.say("%v", err)
		return ExitFailed
	}
	if !o.Background {
		return d.foreground(spec)
	}
	return d.background(o, spec)
}

// checkStart refuses options that cannot work together.
func checkStart(o SSDOptions) error {
	if o.Exec == "" {
		return ErrNoExec
	}
	if o.MakePid && o.Pidfile == "" {
		return ErrNeedsPidfile
	}
	return nil
}

// foreground runs the program and returns its status.
func (d SSD) foreground(spec Spec) int {
	code, err := d.Procs.Run(spec)
	if err != nil {
		d.say(msgNamed, spec.Argv[0], err)
		return ExitFailed
	}
	return code
}

// background starts the program detached, records its pid, and with
// --wait checks it is still alive after that long.
func (d SSD) background(o SSDOptions, spec Spec) int {
	pid, err := d.Procs.StartDetached(spec)
	if err != nil {
		d.say(msgNamed, o.Exec, err)
		return ExitFailed
	}
	if o.MakePid {
		if err := d.Pids.Write(o.Pidfile, pid); err != nil {
			d.say(msgNamed, o.Pidfile, err)
			return ExitFailed
		}
	}
	if o.Wait > 0 {
		d.Clock.Sleep(o.Wait)
		if d.Procs.Signal(pid, 0) != nil {
			d.say(msgNamed, o.Exec, ErrDiedAtOnce)
			return ExitFailed
		}
	}
	return ExitOK
}

// spec is the program's Spec, with its log files opened (the closers are
// for the caller once the program has its own copies).
func (d SSD) spec(o SSDOptions) (Spec, []io.Closer, error) {
	spec := Spec{Argv: append([]string{o.Exec}, o.Args...), Env: o.Env, Dir: o.Chdir, User: o.User, Umask: o.Umask}
	var closers []io.Closer
	var err error
	if spec.Stdout, err = d.openLog(o.Stdout, &closers); err != nil {
		return spec, closers, err
	}
	spec.Stderr, err = d.openLog(o.Stderr, &closers)
	return spec, closers, err
}

// Stop signals the program by the schedule until it has gone. Nothing to
// stop is success: stopping is idempotent.
func (d SSD) Stop(o SSDOptions) int {
	pids, err := d.targets(o)
	if err != nil {
		d.say("%v", err)
		return ExitUsage
	}
	if len(pids) == 0 {
		return ExitOK
	}
	sig := syscall.SIGTERM
	if o.Signal != "" {
		if sig, err = ParseSignal(o.Signal); err != nil {
			d.say(msgNamed, o.Signal, err)
			return ExitUsage
		}
	}
	steps, err := ParseRetry(o.Retry, sig)
	if err != nil {
		d.say(msgNamed, o.Retry, err)
		return ExitUsage
	}
	return d.runSchedule(pids, steps)
}

// targets are the pids to stop: the pidfile's, else those running the
// program by name.
func (d SSD) targets(o SSDOptions) ([]int, error) {
	if o.Pidfile != "" {
		if pid, ok := d.livePid(o.Pidfile); ok {
			return []int{pid}, nil
		}
		return nil, nil
	}
	name := o.Name
	if name == "" {
		name = filepath.Base(o.Exec)
	}
	if name == "" || name == "." {
		return nil, ErrNoTarget
	}
	return d.Procs.ByName(name), nil
}

// runSchedule sends each step's signal and waits for the processes to go.
func (d SSD) runSchedule(pids []int, steps []RetryStep) int {
	for _, step := range steps {
		for _, pid := range pids {
			_ = d.Procs.Signal(pid, step.Signal)
		}
		if d.awaitGone(pids, step.Wait) {
			return ExitOK
		}
	}
	d.say("%v (pids %v)", ErrNotStopped, pids)
	return ExitFailed
}

// awaitGone waits up to d for every pid to have exited.
func (d SSD) awaitGone(pids []int, wait time.Duration) bool {
	deadline := d.Clock.Now().Add(wait)
	for {
		if !d.anyAlive(pids) {
			return true
		}
		if !d.Clock.Now().Before(deadline) {
			return false
		}
		d.Clock.Sleep(pollEvery)
	}
}

// anyAlive reports whether any pid still exists.
func (d SSD) anyAlive(pids []int) bool {
	for _, pid := range pids {
		if d.Procs.Signal(pid, 0) == nil {
			return true
		}
	}
	return false
}

// livePid is the pidfile's pid when it names a live process.
func (d SSD) livePid(pidfile string) (int, bool) {
	if pidfile == "" {
		return 0, false
	}
	pid, err := d.Pids.Read(pidfile)
	if err != nil {
		return 0, false
	}
	return pid, d.Procs.Signal(pid, 0) == nil
}

// closeAll closes what was opened for a program.
func closeAll(cs []io.Closer) {
	for _, c := range cs {
		_ = c.Close()
	}
}

// openLog opens a log for appending ("" is none) and remembers to close it.
func (d SSD) openLog(path string, closers *[]io.Closer) (io.Writer, error) {
	if path == "" {
		return nil, nil
	}
	w, err := d.Files.Append(path)
	if err != nil {
		return nil, err
	}
	*closers = append(*closers, w)
	return w, nil
}

// say logs a message under start-stop-daemon's name.
func (d SSD) say(format string, args ...any) { d.Log("start-stop-daemon: "+format, args...) }
