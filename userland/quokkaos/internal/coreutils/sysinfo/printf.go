package sysinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printfmt"
)

// printfTool prints FORMAT expanded against its ARGUMENTs, as GNU printf:
// the format reused while arguments remain, C's conversions, %b, %q and
// backslash escapes (internal/printfmt, which the shell's builtin shares).
// A bad argument is reported and printing goes on, status 1.
type printfTool struct{}

func (printfTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	if len(args) > 0 && args[0] == "--" {
		args = args[1:]
	}
	if len(args) == 0 {
		return missingOperand(env, "printf")
	}
	text, errs, bad := printfmt.Format(args[0], args[1:])
	status := emit(env, "printf", text)
	for _, e := range errs {
		_, _ = env.Stderr.Write([]byte("printf: " + e + "\n"))
		status = 1
	}
	if bad {
		status = 1
	}
	return status
}
