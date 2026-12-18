package sysinfo

import (
	"context"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const nprocUsage = "nproc [--all] [--ignore=N]"

// nprocTool prints the number of processing units, as GNU nproc: without
// --all, OMP_NUM_THREADS and OMP_THREAD_LIMIT are honoured as GNU's are;
// --ignore=N takes N off. It never prints less than 1. (minikern has no
// CPU affinity, so --all and the default count the same CPUs.)
type nprocTool struct{}

func (nprocTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("nproc", nprocUsage, env.Stderr)
	all := fs.Bool("all", false, "print the number of installed processors")
	ignore := fs.String("ignore", "0", "if possible, exclude N processing units")
	operands, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		return extraOperand(env, "nproc", operands[0])
	}
	skip, err := strconv.ParseUint(*ignore, 10, 32)
	if err != nil {
		return usageFail(env, "nproc", "invalid number: "+coreutils.QuoteAlways(*ignore), 1)
	}
	n := uint64(max(env.Sys.NumCPU(), 1)) // #nosec G115 -- at least 1
	if !*all {
		n = ompLimit(n, coreutils.Getenv(env, "OMP_NUM_THREADS"), coreutils.Getenv(env, "OMP_THREAD_LIMIT"))
	}
	n = max(n-min(skip, n), 1)
	return emit(env, "nproc", strconv.FormatUint(n, 10)+"\n")
}
