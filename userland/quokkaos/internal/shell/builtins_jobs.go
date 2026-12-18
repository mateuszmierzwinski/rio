package shell

import (
	"fmt"
	"io"
	"sort"
	"strconv"
	"strings"
	"syscall"
)

type waitCmd struct{}

func (waitCmd) Help() string {
	return "wait [pid…]         wait for background jobs; status of the last"
}

// Run waits for the named jobs, or for all of them.
func (waitCmd) Run(s *Shell, args []string, _, _ io.Writer) int {
	if len(args) == 1 {
		for _, j := range s.jobs.all() {
			s.waitJob(j.pid)
		}
		return 0
	}
	status := 0
	for _, a := range args[1:] {
		pid, err := strconv.Atoi(a)
		if err != nil {
			s.errorf("wait: `%s': not a pid or valid job spec", a)
			status = 2
			continue
		}
		if status = s.waitJob(pid); status == 127 {
			s.errorf("wait: pid %d is not a child of this shell", pid)
		}
	}
	return status
}

type trapCmd struct{}

func (trapCmd) Help() string {
	return "trap [action] [condition…]  run action on a signal or EXIT ('' ignores, - resets)"
}

// Run lists the traps, or sets an action for conditions.
func (trapCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	args = args[1:]
	if len(args) > 0 && args[0] == "--" {
		args = args[1:]
	}
	if len(args) == 0 || len(args) == 1 && args[0] == "-p" {
		s.printTraps(out)
		return 0
	}
	action, conds := args[0], args[1:]
	if isAllDigits(action) {
		action, conds = "-", args // trap N…: reset them all
	}
	status := 0
	for _, c := range conds {
		name, sig, ok := signalName(c)
		if !ok {
			s.errorf("trap: %s: invalid signal specification", c)
			status = 1
			continue
		}
		s.setTrap(name, sig, action)
	}
	return status
}

// printTraps lists the traps as commands that would set them, EXIT first
// and then by signal number.
func (s *Shell) printTraps(out io.Writer) {
	names := make([]string, 0, len(s.traps.handlers))
	for name := range s.traps.handlers {
		names = append(names, name)
	}
	sort.Slice(names, func(a, b int) bool { return signalNumbers[names[a]] < signalNumbers[names[b]] })
	for _, name := range names {
		_, _ = fmt.Fprintf(out, "trap -- %s %s\n", singleQuote(s.traps.handlers[name]), name)
	}
}

// killCmd sends a signal to processes: by pid, to a background job of this
// shell, or (QuokkaOS's extension) to every process of a program name.
type killCmd struct{}

func (killCmd) Help() string {
	return "kill [-s sig|-sig|-N] pid|name…  signal processes (default TERM); kill -l lists signals"
}

// Run sends the signal, or lists signal names with -l.
func (killCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	if len(args) > 1 && args[1] == "-l" {
		return listSignals(out, args[2:])
	}
	sig, targets, err := killArgs(args[1:])
	if err != nil {
		return s.fail(nil, "kill", err)
	}
	status := 0
	for _, t := range targets {
		if err := s.signalTarget(t, sig); err != nil {
			s.errorf("kill: %s: %s", t, errText(err))
			status = 1
		}
	}
	return status
}

// signalTarget signals one target: an in-process job is stopped as if the
// signal had killed it; a pid is signalled; a name means every process of
// that program.
func (s *Shell) signalTarget(t string, sig syscall.Signal) error {
	pid, err := strconv.Atoi(t)
	if err != nil {
		return s.signalByName(t, sig)
	}
	if j := s.jobs.get(pid); j != nil && pid > syntheticPidBase {
		if sig != 0 {
			j.stop(128 + int(sig))
		}
		return nil
	}
	return s.procs.Signal(pid, sig)
}

// signalByName signals every process running a program.
func (s *Shell) signalByName(name string, sig syscall.Signal) error {
	pids, err := pidsOf(name)
	for _, pid := range pids {
		err = firstErr(err, s.procs.Signal(pid, sig))
	}
	return err
}

// killArgs reads the signal (-N, -NAME, -s NAME; TERM by default; 0 only
// checks that the process exists) and at least one target.
func killArgs(args []string) (syscall.Signal, []string, error) {
	sig := syscall.SIGTERM
	if len(args) > 1 && args[0] == "-s" {
		s, ok := parseSignal(args[1])
		if !ok {
			return 0, nil, fmt.Errorf("%s: invalid signal specification", args[1])
		}
		sig, args = s, args[2:]
	} else if len(args) > 0 && strings.HasPrefix(args[0], "-") && args[0] != "--" {
		s, ok := parseSignal(args[0][1:])
		if !ok {
			return 0, nil, fmt.Errorf("bad signal %q", args[0])
		}
		sig, args = s, args[1:]
	}
	if len(args) > 0 && args[0] == "--" {
		args = args[1:]
	}
	if len(args) == 0 {
		return 0, nil, fmt.Errorf("usage: kill [-s sig|-sig] pid|name…")
	}
	return sig, args, nil
}

// parseSignal reads a signal by number (0 to 64) or name.
func parseSignal(spec string) (syscall.Signal, bool) {
	if n, err := strconv.Atoi(spec); err == nil {
		return syscall.Signal(n), n >= 0 && n <= 64
	}
	_, sig, ok := signalName(spec)
	return sig, ok && sig != 0
}

// listSignals is kill -l: every name, or the name of each status given.
func listSignals(out io.Writer, statuses []string) int {
	if len(statuses) == 0 {
		names := make([]string, 0, len(signalNumbers))
		for name := range signalNumbers {
			names = append(names, name)
		}
		sort.Slice(names, func(a, b int) bool { return signalNumbers[names[a]] < signalNumbers[names[b]] })
		_, _ = fmt.Fprintln(out, strings.Join(names, " "))
		return 0
	}
	status := 0
	for _, st := range statuses {
		n, err := strconv.Atoi(st)
		name, _, ok := signalName(strconv.Itoa(n & 0x7f))
		if err != nil || !ok {
			status = 1
			continue
		}
		_, _ = fmt.Fprintln(out, name)
	}
	return status
}
