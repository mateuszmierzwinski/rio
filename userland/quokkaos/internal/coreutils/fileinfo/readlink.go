package fileinfo

import (
	"context"
	"flag"
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// readlink's usage and its no-value letters.
const (
	readlinkUsage = "readlink [-f|-e|-m] [-nqsvz] file..."
	readlinkBools = "femnqsvz"
)

// readlinkTool prints a link's target, or with -f, -e or -m the whole
// path canonicalised. Failures are silent unless -v, as GNU's.
type readlinkTool struct{}

// Run prints each operand's answer; status 1 if any had none.
func (readlinkTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseReadlinkArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	status := 0
	for _, op := range operands {
		s, err := readlinkOne(env, o, op)
		if err != nil {
			status = reportIf(env, "readlink", op, err, o.verbose)
			continue
		}
		_, _ = fmt.Fprint(env.Stdout, s)
		if !o.noNewline {
			_, _ = fmt.Fprint(env.Stdout, terminator(o.zero))
		}
	}
	return status
}

// parseReadlinkArgs reads readlink's options; -n with several operands is
// ignored, with GNU's warning.
func parseReadlinkArgs(env *coreutils.Env, args []string) (readlinkOptions, []string, error) {
	var o readlinkOptions
	var quiet bool
	fs := getopt.NewFlagSet("readlink", readlinkUsage, env.Stderr)
	bindCanonModes(fs, &o.mode, &o.canon)
	fs.BoolVar(&o.noNewline, "n", false, "no newline after the answer")
	fs.BoolVar(&o.noNewline, "no-newline", false, "as -n")
	fs.BoolVar(&o.zero, "z", false, "end each answer with NUL")
	fs.BoolVar(&o.zero, "zero", false, "as -z")
	fs.BoolVar(&o.verbose, "v", false, "report errors")
	fs.BoolVar(&o.verbose, "verbose", false, "as -v")
	fs.BoolVar(&quiet, "q", false, "do not report errors (the default)")
	fs.BoolVar(&quiet, "s", false, "as -q")
	operands, err := getopt.Parse(fs, args, readlinkBools, "")
	if err == nil && len(operands) == 0 {
		err = missingOperand(env, "readlink")
	}
	if err == nil && o.noNewline && len(operands) > 1 {
		_, _ = fmt.Fprintln(env.Stderr, "readlink: ignoring --no-newline with multiple arguments")
		o.noNewline = false
	}
	return o, operands, err
}

// bindCanonModes binds -f, -e and -m (the last given wins) and records
// that one was given.
func bindCanonModes(fs *flag.FlagSet, mode *int, given *bool) {
	*mode = canonParents
	fs.Var(choiceFlag{dst: mode, val: canonParents, also: given}, "f", "canonicalise; all but the last component must exist")
	fs.Var(choiceFlag{dst: mode, val: canonParents, also: given}, "canonicalize", "as -f")
	fs.Var(choiceFlag{dst: mode, val: canonExisting, also: given}, "e", "canonicalise; every component must exist")
	fs.Var(choiceFlag{dst: mode, val: canonExisting, also: given}, "canonicalize-existing", "as -e")
	fs.Var(choiceFlag{dst: mode, val: canonMissing, also: given}, "m", "canonicalise; nothing need exist")
	fs.Var(choiceFlag{dst: mode, val: canonMissing, also: given}, "canonicalize-missing", "as -m")
}

// readlinkOne is one operand's answer: its target, or canonicalised.
func readlinkOne(env *coreutils.Env, o readlinkOptions, op string) (string, error) {
	if o.canon {
		return newResolver(env.FS, o.mode, true).canonicalize(op)
	}
	s, err := env.FS.Readlink(op)
	return s, coreutils.CleanErr(err)
}

// reportIf reports "cmd: op: err" when loud, and is status 1 either way.
func reportIf(env *coreutils.Env, cmd, op string, err error, loud bool) int {
	if loud {
		coreutils.ReportFile(env, cmd, op, coreutils.CleanErr(err))
	}
	return 1
}
