package sysinfo

import (
	"context"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const printenvUsage = "printenv [-0] [NAME]..."

// printenvTool prints the environment, or the values of the NAMEs, as GNU
// printenv: status 1 when any NAME is unset.
type printenvTool struct{}

func (printenvTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("printenv", printenvUsage, env.Stderr)
	null := fs.Bool("0", false, "end each output line with NUL, not newline")
	fs.BoolVar(null, "null", false, "same as -0")
	names, err := getopt.Parse(fs, args, "0", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(names) == 0 {
		return printEnviron(env, "printenv", env.Environ, *null)
	}
	var b strings.Builder
	status := 0
	for _, name := range names {
		v, ok := lookupEnv(env.Environ, name)
		if !ok || strings.Contains(name, "=") {
			status = 1
			continue
		}
		b.WriteString(v)
		b.WriteByte(terminator(*null))
	}
	return max(emit(env, "printenv", b.String()), status)
}
