package fields

import (
	"bufio"
	"context"
	"flag"
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const uniqUsage = "uniq [OPTION]... [INPUT [OUTPUT]]"

// uniqTool is uniq: it writes INPUT with each run of equal adjacent lines
// folded into one, to OUTPUT or standard output.
type uniqTool struct{}

// Run folds the runs, streaming: only the current run's first line is held.
func (uniqTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseUniqArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	in, out := coreutils.Stdin, ""
	if len(operands) > 0 {
		in = operands[0]
	}
	if len(operands) > 1 && operands[1] != coreutils.Stdin {
		out = operands[1]
	}
	err = withOutput(env, out, func(w *bufio.Writer) error {
		if st := coreutils.ForEachInput(env, "uniq", []string{in}, uniqInput(ctx, o, w)); st != 0 {
			return errReported
		}
		return nil
	})
	return uniqStatus(env, err)
}

// uniqInput is the ForEachInput body folding one input's runs into w.
func uniqInput(ctx context.Context, o uniqOptions, w *bufio.Writer) func(r io.Reader, _ string) error {
	return func(r io.Reader, _ string) error {
		run := &uniqRun{o: o, w: w}
		err := eachRecord(ctx, r, '\n', func(line string) error {
			run.add(line)
			return nil
		})
		run.flush()
		return err
	}
}

// uniqStatus is the status for uniq's outcome, reporting an output error.
func uniqStatus(env *coreutils.Env, err error) int {
	switch err {
	case nil:
		return 0
	case errReported:
		return 1
	}
	return reportErr(env, "uniq", err)
}

// parseUniqArgs reads uniq's options and at most two operands.
func parseUniqArgs(env *coreutils.Env, args []string) (uniqOptions, []string, error) {
	fs := getopt.NewFlagSet("uniq", uniqUsage, env.Stderr)
	var o uniqOptions
	defineUniqFlags(fs, &o)
	operands, err := getopt.Parse(fs, args, "cdDui", "fsw")
	if err != nil {
		return o, nil, err
	}
	if err = checkUniqOptions(o, operands); err != nil {
		usageError(env, "uniq", err)
		return o, nil, getopt.ErrUsage
	}
	return o, operands, nil
}

// defineUniqFlags defines uniq's options on fs, into o.
func defineUniqFlags(fs *flag.FlagSet, o *uniqOptions) {
	boolOption(fs, &o.count, "prefix lines by the number of occurrences", "c", "count")
	boolOption(fs, &o.dupOnly, "only print duplicate lines, one for each group", "d", "repeated")
	boolOption(fs, &o.allRepeated, "print all duplicate lines", "D", "all-repeated")
	boolOption(fs, &o.uniqOnly, "only print unique lines", "u", "unique")
	boolOption(fs, &o.ignoreCase, "ignore differences in case when comparing", "i", "ignore-case")
	for _, n := range []string{"f", "skip-fields"} {
		fs.IntVar(&o.skipFields, n, 0, "avoid comparing the first N fields")
	}
	for _, n := range []string{"s", "skip-chars"} {
		fs.IntVar(&o.skipChars, n, 0, "avoid comparing the first N characters")
	}
	for _, n := range []string{"w", "check-chars"} {
		fs.IntVar(&o.width, n, 0, "compare no more than N characters in lines")
	}
}

// checkUniqOptions refuses negative counts, -c with -D, and a third operand.
func checkUniqOptions(o uniqOptions, operands []string) error {
	switch {
	case o.skipFields < 0:
		return invalidValueError{"number of fields to skip", fmt.Sprint(o.skipFields)}
	case o.skipChars < 0:
		return invalidValueError{"number of bytes to skip", fmt.Sprint(o.skipChars)}
	case o.width < 0:
		return invalidValueError{"number of bytes to compare", fmt.Sprint(o.width)}
	case o.count && o.allRepeated:
		return errCountAllRepeated
	case len(operands) > 2:
		return operandError{extra: true, operand: operands[2]}
	}
	return nil
}

// add takes the next line: one more of the current run, or a new run.
func (u *uniqRun) add(line string) {
	key := uniqKey(line, u.o)
	if u.have && u.same(key) {
		u.cur.count++
		u.repeat(line)
		return
	}
	u.flush()
	u.cur, u.have = uniqGroup{line: line, key: key, count: 1}, true
}

// same is whether key equals the current run's, case folded with -i.
func (u *uniqRun) same(key string) bool {
	if u.o.ignoreCase {
		return strings.EqualFold(key, u.cur.key)
	}
	return key == u.cur.key
}

// repeat is -D: every line of a run of two or more is printed as it comes.
func (u *uniqRun) repeat(line string) {
	if !u.o.allRepeated {
		return
	}
	if u.cur.count == 2 {
		writeRecord(u.w, u.cur.line, '\n')
	}
	writeRecord(u.w, line, '\n')
}

// flush prints the finished run as -c, -d and -u ask.
func (u *uniqRun) flush() {
	if !u.have || u.o.allRepeated || (u.o.dupOnly && u.cur.count < 2) || (u.o.uniqOnly && u.cur.count > 1) {
		return
	}
	if u.o.count {
		_, _ = fmt.Fprintf(u.w, "%7d ", u.cur.count)
	}
	writeRecord(u.w, u.cur.line, '\n')
}
