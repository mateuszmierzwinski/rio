package main

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"os/signal"
	"strings"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/daemonos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/proc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/daemon"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/logfile"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ready"
)

// reportFd is the descriptor the supervisor reports its start on: the
// first of ExtraFiles.
const reportFd = 3

// startGrace is how long --start waits beyond the readiness timeout for the
// supervisor's verdict before giving up on it.
const startGrace = 30 * time.Second

// errNoVerdict is a supervisor that went away without saying how its start went.
var errNoVerdict = errors.New("the supervisor exited without reporting")

// startDetached runs this program again as the supervisor, in a session of
// its own, and waits for it to report the start: "ok", or why not.
func startDetached(o daemon.SuperviseOptions) int {
	if daemon.SupervisorStatus(daemonos.Pids{}, daemonos.Procs{}, o.Pidfile) == 0 {
		fmt.Fprintf(os.Stderr, "supervise-daemon: %s is already supervised\n", o.Name)
		return daemon.ExitRunning
	}
	r, w, err := os.Pipe()
	if err != nil {
		return fail(err)
	}
	if err := spawnSupervisor(w); err != nil {
		return fail(err)
	}
	_ = w.Close()
	return awaitVerdict(r)
}

// spawnSupervisor starts the supervisor half with the report pipe.
func spawnSupervisor(report *os.File) error {
	self, err := selfPath(os.Executable, os.Args[0], exec.LookPath)
	if err != nil {
		return err
	}
	args := append([]string{os.Args[1], "-supervise"}, os.Args[2:]...)
	cmd := exec.Command(self, args...) // #nosec G204 G702 -- this program, re-run as its detached half
	cmd.Env, cmd.ExtraFiles = os.Environ(), []*os.File{report}
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: true}
	if err := cmd.Start(); err != nil {
		return err
	}
	return cmd.Process.Release()
}

// awaitVerdict reads the supervisor's one-line report.
func awaitVerdict(r *os.File) int {
	_ = r.SetReadDeadline(time.Now().Add(startGrace + time.Minute))
	line, err := bufio.NewReader(r).ReadString('\n')
	if err != nil && line == "" {
		return fail(errNoVerdict)
	}
	if line = strings.TrimSpace(line); line != "ok" {
		fmt.Fprintf(os.Stderr, "supervise-daemon: %s\n", line)
		return daemon.ExitFailed
	}
	return daemon.ExitOK
}

// superviseChild is the supervisor: it records its pid, starts the service,
// reports, and supervises until SIGTERM. Its pidfile stays when the service
// gave up, which is how status tells crashed from stopped.
func superviseChild(o daemon.SuperviseOptions) int {
	report := reporter(os.NewFile(reportFd, "report"))
	if err := (daemonos.Pids{}).Write(o.Pidfile, os.Getpid()); err != nil {
		report(err)
		return daemon.ExitFailed
	}
	logw, logf := openLog(o)
	defer func() { _ = logw.Close() }()
	stop := make(chan os.Signal, 1) // one stop request is all that matters
	signal.Notify(stop, syscall.SIGTERM, syscall.SIGINT)
	sup := daemon.Supervisor{Launcher: proc.Launcher{Log: logf, Reap: proc.NewReaper(logf)},
		Logs: singleLog{w: logw}, Prober: ready.NetProber{Exists: exists}, Log: logf}
	code := sup.Run(o, report, stopOn(stop))
	if code != 32 {
		_ = (daemonos.Pids{}).Remove(o.Pidfile)
	}
	return code
}

// reporter writes the start's verdict once and closes the pipe.
func reporter(pipe *os.File) func(error) {
	return func(err error) {
		if pipe == nil {
			return
		}
		msg := "ok"
		if err != nil {
			msg = err.Error()
		}
		_, _ = fmt.Fprintln(pipe, msg)
		_ = pipe.Close()
		pipe = nil
	}
}

// stopOn turns the signal channel into the stop channel Run waits on.
func stopOn(sigs <-chan os.Signal) <-chan struct{} {
	done := make(chan struct{})
	go func() {
		<-sigs
		close(done)
	}()
	return done
}

// stopSupervisor stops the service by stopping its supervisor: TERM, then
// KILL if it has not gone after the stop timeout and a grace period.
func stopSupervisor(o daemon.SuperviseOptions) int {
	ssd := daemon.SSD{Procs: daemonos.Procs{}, Pids: daemonos.Pids{}, Clock: daemonos.Clock{}, Files: osfs.Store{},
		Log: func(format string, args ...any) { fmt.Fprintf(os.Stderr, format+"\n", args...) }}
	wait := 15
	if f, err := o.File(); err == nil && f.Stop.Timeout.D > 0 {
		wait = int(f.Stop.Timeout.D/time.Second) + 5
	}
	code := ssd.Stop(daemon.SSDOptions{Pidfile: o.Pidfile, Retry: fmt.Sprintf("TERM/%d/KILL/5", wait)})
	_ = (daemonos.Pids{}).Remove(o.Pidfile)
	return code
}

// openLog opens the service's log; the supervisor's own messages go there too.
func openLog(o daemon.SuperviseOptions) (io.WriteCloser, func(string, ...any)) {
	w, err := logfile.New(osfs.Store{}, o.Log, *logCap)
	if err != nil {
		return nopCloser{}, func(string, ...any) { /* no log could be opened: messages are dropped */ }
	}
	return w, func(format string, args ...any) { _, _ = fmt.Fprintf(w, format+"\n", args...) }
}

// singleLog is the one log a supervised service writes to.
type singleLog struct{ w io.Writer }

// Open hands every start the same log.
func (l singleLog) Open(string) (io.WriteCloser, error) { return nopCloser(l), nil }

// nopCloser is a writer whose Close leaves the log open for the next start.
type nopCloser struct{ w io.Writer }

func (n nopCloser) Write(p []byte) (int, error) {
	if n.w == nil {
		return len(p), nil
	}
	return n.w.Write(p)
}
func (nopCloser) Close() error { return nil }

// exists reports whether a path exists, for --ready-file.
func exists(p string) bool {
	_, err := os.Stat(p)
	return err == nil
}

// fail reports an error and returns the failure status.
func fail(err error) int {
	fmt.Fprintf(os.Stderr, "supervise-daemon: %v\n", err)
	return daemon.ExitFailed
}

// installedPath is where make_root.sh installs this program; the last resort
// when neither the kernel nor argv can say where the running binary is.
const installedPath = "/sbin/supervise-daemon"

// selfPath is the path to re-run this program as its detached half.
//
// **os.Executable reads /proc/self/exe, which minikern does not provide**
// (EINVAL): on the board, 2026-12-14, every service failed to start for it
// and the board came up with no sshd. So argv[0] is used when the kernel
// cannot say — as given when absolute, else looked up on PATH — and the
// installed path when that fails too.
func selfPath(executable func() (string, error), argv0 string,
	lookPath func(string) (string, error)) (string, error) {
	if self, err := executable(); err == nil {
		return self, nil
	}
	if strings.HasPrefix(argv0, "/") {
		return argv0, nil
	}
	if found, err := lookPath(argv0); err == nil && strings.HasPrefix(found, "/") {
		return found, nil
	}
	return installedPath, nil
}
