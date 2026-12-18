package sysinfo

import (
	"context"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const sleepUsage = "sleep NUMBER[SUFFIX]..."

// sleepTool waits for the sum of its operands, as GNU sleep: each a number
// (fractions and "inf" allowed) with an optional suffix s, m, h or d. ^C
// (ctx ending) cuts the wait short, with status 1.
type sleepTool struct{}

func (sleepTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("sleep", sleepUsage, env.Stderr)
	operands, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) == 0 {
		return missingOperand(env, "sleep")
	}
	var total time.Duration
	for _, op := range operands {
		d, err := parseInterval(op)
		if err != nil {
			return usageFail(env, "sleep", "invalid time interval "+coreutils.QuoteAlways(op), 1)
		}
		total = addSaturating(total, d)
	}
	if !env.Sys.Sleep(ctx, total) {
		return 1
	}
	return 0
}
