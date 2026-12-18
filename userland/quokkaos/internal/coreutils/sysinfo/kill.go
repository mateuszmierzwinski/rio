package sysinfo

import (
	"context"
	"errors"
	"fmt"
	"strconv"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// killTool sends a signal to processes, as GNU kill: -s SIG, -SIG or
// -n NUM chooses it (by name, with or without SIG, or number; TERM by
// default); -l lists names (or translates the operands between name and
// number, an exit status above 128 included); -L or -t prints the table.
//
// Every word starting with - before -- is an option, so a negative PID
// (a process group, or -1, every process) can only follow --; PID 0 (the
// whole process group) is refused there too, where GNU warns it is rarely
// meant.
type killTool struct{}

func (killTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, err := parseKillArgs(args)
	if err != nil {
		return usageFail(env, "kill", err.Error(), 1)
	}
	switch {
	case o.list || o.table:
		return listSignals(env, o)
	case len(o.operands) == 0:
		return usageFail(env, "kill", "no process ID specified", 1)
	}
	status := 0
	for i, op := range o.operands {
		status = max(status, signalOne(env, op, o.sig, i >= o.explicit))
	}
	return status
}

// parseKillArgs reads kill's options and its operands.
func parseKillArgs(args []string) (killOptions, error) {
	o := killOptions{sig: sigTERM, explicit: len(args)}
	for i := 0; i < len(args); i++ {
		a := args[i]
		switch {
		case a == "--":
			o.explicit = len(o.operands)
			o.operands = append(o.operands, args[i+1:]...)
			return o, nil
		case len(a) > 1 && a[0] == '-':
			used, err := o.option(a, args[i+1:])
			if err != nil {
				return o, err
			}
			i += used
		default:
			o.operands = append(o.operands, a)
		}
	}
	o.explicit = len(o.operands)
	return o, nil
}

// option applies one option word; it returns how many following words it
// took as its value.
func (o *killOptions) option(word string, rest []string) (int, error) {
	switch word {
	case "-l", "--list":
		o.list = true
		return 0, nil
	case "-L", "-t", "--table":
		o.table = true
		return 0, nil
	case "-s", "--signal", "-n":
		if len(rest) == 0 {
			return 0, errNeedsArgument(strings.TrimLeft(word, "-"))
		}
		return 1, o.setSignal(rest[0])
	}
	if v, ok := strings.CutPrefix(word, "--signal="); ok {
		return 0, o.setSignal(v)
	}
	if len(word) > 2 && (word[1] == 's' || word[1] == 'n') {
		return 0, o.setSignal(word[2:]) // -sSIG, -nNUM: the value joined, as getopt reads it
	}
	if strings.HasPrefix(word, "--") {
		return 0, errUnrecognized(word)
	}
	return 0, o.setSignal(word[1:])
}

// setSignal chooses the signal; a second choice is refused, as GNU's.
func (o *killOptions) setSignal(s string) error {
	if o.sigGiven {
		return errors.New("multiple signals specified")
	}
	n, err := parseSignal(s)
	if err != nil {
		return fmt.Errorf("%s: %w", coreutils.QuoteAlways(s), err)
	}
	o.sig, o.sigGiven = n, true
	return nil
}

// signalOne sends sig to the process operand names. Zero or a negative
// PID, which reaches a whole group or every process, is accepted only
// after --.
func signalOne(env *coreutils.Env, operand string, sig int, explicit bool) int {
	pid, err := strconv.Atoi(operand)
	if err != nil {
		return coreutils.Report(env, "kill", errors.New(coreutils.QuoteAlways(operand)+": invalid process id"))
	}
	if pid <= 0 && !explicit {
		return coreutils.Report(env, "kill", errors.New("refusing to signal PID "+operand+
			" (a whole process group, or every process) unless it follows --"))
	}
	if err := env.Sys.Kill(pid, syscall.Signal(sig)); err != nil {
		return coreutils.ReportFile(env, "kill", operand, err)
	}
	return 0
}

// listSignals is -l and -L: every signal, or the operands translated.
func listSignals(env *coreutils.Env, o killOptions) int {
	if len(o.operands) == 0 {
		return emit(env, "kill", signalListing(allSignals(), o.table))
	}
	var b strings.Builder
	status := 0
	for _, op := range o.operands {
		line, err := translateSignal(op, o.table)
		if err != nil {
			status = coreutils.Report(env, "kill", fmt.Errorf("%s: %w", coreutils.QuoteAlways(op), err))
			continue
		}
		b.WriteString(line)
	}
	return max(emit(env, "kill", b.String()), status)
}
