package openrc

import (
	"io"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ready"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// viaSSD is the default start, stop or status under start-stop-daemon.
func (d daemonCmd) viaSSD(s *shell.Shell, action string, out, errOut io.Writer) int {
	switch action {
	case "start":
		return d.ssdStart(s)
	case "stop":
		return s.RunProgram(d.ssdStopArgv(s))
	}
	code := d.pidfileStatus(s)
	printStatus(out, code)
	return code
}

// ssdStart runs start-stop-daemon --start and then waits for readiness,
// which start-stop-daemon itself knows nothing about.
func (d daemonCmd) ssdStart(s *shell.Shell) int {
	argv := appendOptions(s, []string{"start-stop-daemon", "--start"}, ssdStartOptions)
	command, _ := s.Var("command")
	argv = append(argv, "--exec", command)
	if bg, _ := s.Var("command_background"); yes(bg) {
		if p, _ := s.Var("pidfile"); p == "" {
			s.Errorf("%s: %v", d.rc.svc.Name, errNoPidfile)
			return 1
		}
		argv = append(argv, "--background", "--make-pidfile")
	}
	argv, err := d.appendCommand(s, argv)
	if err != nil {
		s.Errorf("%s: command_args: %v", d.rc.svc.Name, err)
		return 1
	}
	if code := s.RunProgram(argv); code != 0 {
		return code
	}
	return d.awaitReady(s)
}

// ssdStopArgv is start-stop-daemon --stop for this service.
func (d daemonCmd) ssdStopArgv(s *shell.Shell) []string {
	argv := appendOptions(s, []string{"start-stop-daemon", "--stop"}, ssdStopOptions)
	if command, _ := s.Var("command"); command != "" {
		argv = append(argv, "--exec", command)
	}
	return argv
}

// awaitReady waits for ready_tcp or ready_file, as long as the pidfile's
// process lives; no check is ready at once.
func (d daemonCmd) awaitReady(s *shell.Shell) int {
	tcp, _ := s.Var("ready_tcp")
	file, _ := s.Var("ready_file")
	timeout, _ := s.Var("ready_timeout")
	f := &service.File{Ready: service.Ready{TCP: tcp, File: file}}
	if t, err := time.ParseDuration(timeout); err == nil {
		f.Ready.Timeout.D = t
	}
	alive := func() bool { return d.pidfileStatus(s) != StatusCrashed }
	err := ready.Wait(d.rc.cfg.Prober, ready.Of(f), alive, d.rc.cfg.Now, d.rc.cfg.Sleep)
	if err != nil {
		s.Errorf("%s: %v", d.rc.svc.Name, err)
		return 1
	}
	return 0
}

// pidfileStatus is started when the pidfile names a live process, crashed
// when it names a dead one, stopped when there is none.
func (d daemonCmd) pidfileStatus(s *shell.Shell) int {
	p, _ := s.Var("pidfile")
	pid, ok := readPid(d.rc.cfg.FS, p)
	if !ok {
		return StatusStopped
	}
	if d.rc.cfg.Procs.Signal(pid, 0) != nil {
		return StatusCrashed
	}
	return StatusStarted
}

// readPid reads a pidfile: a regular file (never through a link) holding a
// pid above 1, so a planted file cannot aim a signal at init or at every
// process.
func readPid(fs port.FileSystem, p string) (int, bool) {
	if p == "" {
		return 0, false
	}
	fi, err := fs.Lstat(p)
	if err != nil || !fi.Mode().IsRegular() {
		return 0, false
	}
	data, err := fs.ReadFile(p)
	if err != nil {
		return 0, false
	}
	pid, err := strconv.Atoi(strings.TrimSpace(string(data)))
	return pid, err == nil && pid > 1 && pid < 1<<22
}
