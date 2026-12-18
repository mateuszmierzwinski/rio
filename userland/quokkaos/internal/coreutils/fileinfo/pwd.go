package fileinfo

import (
	"context"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// pwd's usage and its two modes.
const (
	pwdUsage    = "pwd [-L|-P]" // #nosec G101 -- "pwd" is the command's name, not a password
	pwdPhysical = 0
	pwdLogical  = 1
)

// pwdTool prints the working directory: the kernel's (-P, the default), or
// with -L $PWD when that names it.
type pwdTool struct{}

// Run prints the working directory.
func (pwdTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	mode := pwdPhysical
	fs := getopt.NewFlagSet("pwd", pwdUsage, env.Stderr)
	fs.Var(choiceFlag{dst: &mode, val: pwdLogical}, "L", "use PWD, even if it holds links")
	fs.Var(choiceFlag{dst: &mode, val: pwdLogical}, "logical", "as -L")
	fs.Var(choiceFlag{dst: &mode, val: pwdPhysical}, "P", "resolve every link")
	fs.Var(choiceFlag{dst: &mode, val: pwdPhysical}, "physical", "as -P")
	operands, err := getopt.Parse(fs, args, "LP", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		_, _ = fmt.Fprintln(env.Stderr, "pwd: ignoring non-option arguments")
	}
	if p := coreutils.Getenv(env, "PWD"); mode == pwdLogical && logicalPwdValid(env, p) {
		writeLine(env.Stdout, p, false)
		return 0
	}
	wd, err := env.FS.Getwd()
	if err != nil {
		return coreutils.Report(env, "pwd", coreutils.CleanErr(err))
	}
	writeLine(env.Stdout, wd, false)
	return 0
}

// logicalPwdValid is whether p may stand for the working directory: an
// absolute path with no . or .. in it that is the same file as ".".
func logicalPwdValid(env *coreutils.Env, p string) bool {
	if !strings.HasPrefix(p, "/") {
		return false
	}
	for _, c := range splitComponents(p) {
		if c == "." || c == ".." {
			return false
		}
	}
	a, errA := env.FS.Stat(p)
	b, errB := env.FS.Stat(".")
	if errA != nil || errB != nil {
		return false
	}
	ma, mb := coreutils.MetaOf(a), coreutils.MetaOf(b)
	return ma.Ino == mb.Ino && ma.Dev == mb.Dev
}
