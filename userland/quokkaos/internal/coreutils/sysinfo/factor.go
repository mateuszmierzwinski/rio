package sysinfo

import (
	"context"
	"errors"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const factorUsage = "factor [-h] [NUMBER]..."

// factorTool prints the prime factors of each NUMBER (unsigned 64-bit), or
// of each number read from standard input, as GNU factor: "N: p p p", or
// with -h repeated factors as p^e. A number that is no positive integer
// is reported and the rest still go, status 1. Factoring is Miller-Rabin
// and Pollard's rho, so even a 64-bit semiprime takes milliseconds.
type factorTool struct{}

func (factorTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("factor", factorUsage, env.Stderr)
	exponents := fs.Bool("h", false, "print repeated factors in the form p^e")
	fs.BoolVar(exponents, "exponents", false, "same as -h")
	operands, err := getopt.Parse(fs, args, "h", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		return factorAll(env, operands, *exponents)
	}
	return factorStdin(ctx, env, *exponents)
}

// factorAll factors each operand.
func factorAll(env *coreutils.Env, words []string, exponents bool) int {
	status := 0
	for _, w := range words {
		status = max(status, factorOne(env, w, exponents))
	}
	return status
}

// factorStdin factors every blank-separated word of standard input, line
// by line, stopping when ctx ends.
func factorStdin(ctx context.Context, env *coreutils.Env, exponents bool) int {
	status := 0
	err := coreutils.EachLine(env.Stdin, func(line string, _ bool) error {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		status = max(status, factorAll(env, strings.Fields(line), exponents))
		return nil
	})
	if err != nil && !errors.Is(err, context.Canceled) {
		return coreutils.Report(env, "factor", err)
	}
	return status
}

// factorOne prints one number's factors.
func factorOne(env *coreutils.Env, word string, exponents bool) int {
	n, err := parseFactorOperand(word)
	if err != nil {
		return coreutils.Report(env, "factor", errors.New(coreutils.QuoteAlways(word)+" is not a valid positive integer"))
	}
	return emit(env, "factor", factorLine(n, primeFactors(n), exponents))
}
