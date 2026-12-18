package sysinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const ttyUsage = "tty [-s]"

// ttyTool prints the terminal on standard input, as GNU tty: "not a tty"
// and status 1 when there is none; -s prints nothing, only the status.
type ttyTool struct{}

func (ttyTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("tty", ttyUsage, env.Stderr)
	silent := fs.Bool("s", false, "print nothing, only return an exit status")
	fs.BoolVar(silent, "silent", false, "same as -s")
	fs.BoolVar(silent, "quiet", false, "same as -s")
	operands, err := getopt.Parse(fs, args, "s", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		return usageFail(env, "tty", "extra operand "+coreutils.QuoteAlways(operands[0]), 2)
	}
	name, err := env.Sys.TTYName()
	status := 0
	if err != nil {
		name, status = "not a tty", 1
	}
	if *silent {
		return status
	}
	return max(emit(env, "tty", name+"\n"), status)
}
