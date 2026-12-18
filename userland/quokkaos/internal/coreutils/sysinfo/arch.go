package sysinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// archTool prints the machine's hardware name, as GNU arch (uname -m).
type archTool struct{}

func (archTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("arch", "arch", env.Stderr)
	operands, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		return extraOperand(env, "arch", operands[0])
	}
	u, err := env.Sys.Uname()
	if err != nil {
		return coreutils.Report(env, "arch", err)
	}
	return emit(env, "arch", u.Machine+"\n")
}
