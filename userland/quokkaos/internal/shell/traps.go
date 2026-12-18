package shell

import (
	"os"
	"strconv"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// signalNumbers are the signals by name (Linux numbering, the same on
// riscv64), for trap and kill.
var signalNumbers = map[string]syscall.Signal{
	"HUP": syscall.SIGHUP, "INT": syscall.SIGINT, "QUIT": syscall.SIGQUIT, "ILL": syscall.SIGILL,
	"TRAP": syscall.SIGTRAP, "ABRT": syscall.SIGABRT, "BUS": syscall.SIGBUS, "FPE": syscall.SIGFPE,
	"KILL": syscall.SIGKILL, "USR1": syscall.SIGUSR1, "SEGV": syscall.SIGSEGV, "USR2": syscall.SIGUSR2,
	"PIPE": syscall.SIGPIPE, "ALRM": syscall.SIGALRM, "TERM": syscall.SIGTERM, "CHLD": syscall.SIGCHLD,
	"CONT": syscall.SIGCONT, "STOP": syscall.SIGSTOP, "TSTP": syscall.SIGTSTP, "TTIN": syscall.SIGTTIN,
	"TTOU": syscall.SIGTTOU, "URG": syscall.SIGURG, "XCPU": syscall.SIGXCPU, "XFSZ": syscall.SIGXFSZ,
	"VTALRM": syscall.SIGVTALRM, "PROF": syscall.SIGPROF, "WINCH": syscall.SIGWINCH, "IO": syscall.SIGIO,
	"PWR": syscall.SIGPWR, "SYS": syscall.SIGSYS,
}

// pendingSignals is how many trapped signals may wait for the next safe
// point; more of them in between are dropped, as the kernel merges a
// pending signal with itself.
const pendingSignals = 16

func newTrapTable() *trapTable {
	return &trapTable{handlers: map[string]string{}, pending: make(chan os.Signal, pendingSignals)}
}

// forSubshell is a subshell's traps: ignored signals stay ignored, every
// other trap is reset (XCU 2.12).
func (t *trapTable) forSubshell() *trapTable {
	c := newTrapTable()
	for name, action := range t.handlers {
		if action == "" {
			c.handlers[name] = ""
		}
	}
	return c
}

// signalName resolves a trap or kill condition — INT, SIGINT, int, 2 — to
// its canonical name and number; EXIT (or 0) has number 0.
func signalName(cond string) (string, syscall.Signal, bool) {
	up := strings.TrimPrefix(strings.ToUpper(cond), "SIG")
	if up == "EXIT" || cond == "0" {
		return "EXIT", 0, true
	}
	if sig, ok := signalNumbers[up]; ok {
		return up, sig, true
	}
	n, err := strconv.Atoi(cond)
	if err != nil {
		return "", 0, false
	}
	for name, sig := range signalNumbers {
		if int(sig) == n {
			return name, sig, true
		}
	}
	return "", 0, false
}

// setTrap installs an action for a condition: "-" resets it, "" ignores
// the signal, anything else runs at the next safe point after it arrives.
// A subshell keeps the record but leaves the process's signals alone.
func (s *Shell) setTrap(name string, sig syscall.Signal, action string) {
	if action == "-" {
		delete(s.traps.handlers, name)
	} else {
		s.traps.handlers[name] = action
	}
	if sig == 0 || s.subshell {
		return
	}
	switch action {
	case "-":
		s.signals.Reset(sig)
	case "":
		s.signals.Ignore(sig)
	default:
		s.signals.Notify(s.traps.pending, sig)
	}
}

// runPendingTraps runs the actions of signals that arrived since the last
// safe point.
func (s *Shell) runPendingTraps() error {
	for {
		select {
		case sig := <-s.traps.pending:
			if err := s.runTrapFor(sig); err != nil {
				return err
			}
		default:
			return nil
		}
	}
}

// runTrapFor runs the action trapped for one signal.
func (s *Shell) runTrapFor(sig os.Signal) error {
	num, ok := sig.(syscall.Signal)
	if !ok {
		return nil
	}
	name, _, _ := signalName(strconv.Itoa(int(num)))
	if action := s.traps.handlers[name]; action != "" {
		return s.runTrapAction(action)
	}
	return nil
}

// runTrapAction runs a trap's command text; $? is put back afterwards
// unless the action exits.
func (s *Shell) runTrapAction(action string) error {
	status := s.status
	stmts, err := syntax.Parse(action, syntax.Config{MaxDepth: s.limits.MaxDepth})
	if err != nil {
		s.syntaxError(err, true)
		s.status = status
		return nil
	}
	err = s.runStmts(stmts)
	s.status = status
	return err
}

// runExitTrap runs the EXIT trap once, when the shell (or subshell) ends.
// An exit inside it sets the final status.
func (s *Shell) runExitTrap() {
	action := s.traps.handlers["EXIT"]
	delete(s.traps.handlers, "EXIT")
	if action == "" {
		return
	}
	status := s.status
	if err := s.runTrapAction(action); err != nil {
		if ex, ok := err.(*exitError); ok {
			status = ex.code
		}
	}
	s.status = status
}
