package fileinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// realpath's usage and its no-value letters.
const (
	realpathUsage = "realpath [-e|-m] [-sz] [--relative-to=DIR] file..."
	realpathBools = "emsz"
)

// realpathTool prints each operand as an absolute, canonical path; by
// default all but its last component must exist.
type realpathTool struct{}

// Run prints each operand's canonical path; status 1 if any failed.
func (realpathTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseRealpathArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	rv := newResolver(env.FS, o.mode, !o.noSymlinks)
	base, err := relativeBase(rv, o.relativeTo)
	if err != nil {
		return coreutils.ReportFile(env, "realpath", o.relativeTo, err)
	}
	status := 0
	for _, op := range operands {
		p, err := rv.canonicalize(op)
		if err != nil {
			status = coreutils.ReportFile(env, "realpath", op, err)
			continue
		}
		writeLine(env.Stdout, relativeTo(base, p), o.zero)
	}
	return status
}

// parseRealpathArgs reads realpath's options.
func parseRealpathArgs(env *coreutils.Env, args []string) (realpathOptions, []string, error) {
	o := realpathOptions{mode: canonParents}
	fs := getopt.NewFlagSet("realpath", realpathUsage, env.Stderr)
	fs.Var(choiceFlag{dst: &o.mode, val: canonExisting}, "e", "every component must exist")
	fs.Var(choiceFlag{dst: &o.mode, val: canonExisting}, "canonicalize-existing", "as -e")
	fs.Var(choiceFlag{dst: &o.mode, val: canonMissing}, "m", "no component need exist")
	fs.Var(choiceFlag{dst: &o.mode, val: canonMissing}, "canonicalize-missing", "as -m")
	fs.BoolVar(&o.noSymlinks, "s", false, "do not expand links")
	fs.BoolVar(&o.noSymlinks, "no-symlinks", false, "as -s")
	fs.BoolVar(&o.noSymlinks, "strip", false, "as -s")
	fs.BoolVar(&o.zero, "z", false, "end each path with NUL")
	fs.BoolVar(&o.zero, "zero", false, "as -z")
	fs.StringVar(&o.relativeTo, "relative-to", "", "print paths relative to DIR")
	operands, err := getopt.Parse(fs, args, realpathBools, "")
	if err == nil && len(operands) == 0 {
		err = missingOperand(env, "realpath")
	}
	return o, operands, err
}

// relativeBase is --relative-to's directory canonicalised, "" when none.
func relativeBase(rv resolver, dir string) (string, error) {
	if dir == "" {
		return "", nil
	}
	return rv.canonicalize(dir)
}

// relativeTo is p relative to base, or p itself when there is no base.
func relativeTo(base, p string) string {
	if base == "" {
		return p
	}
	return relativePath(base, p)
}
