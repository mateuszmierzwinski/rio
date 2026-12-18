package fileinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// basename's and dirname's usage and no-value letters.
const (
	basenameUsage = "basename NAME [SUFFIX] | basename -a [-s SUFFIX] [-z] NAME..."
	basenameBools = "az"
	dirnameUsage  = "dirname [-z] NAME..."
)

// basenameTool prints a path's last component, less a suffix.
type basenameTool struct{}

// Run prints the base name of the operand (each one, with -a or -s).
func (basenameTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseBasenameArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	for _, op := range operands {
		writeLine(env.Stdout, baseName(op, o.suffix), o.zero)
	}
	return 0
}

// parseBasenameArgs reads basename's options and operands: without -a
// (which -s implies) there is one name and an optional suffix.
func parseBasenameArgs(env *coreutils.Env, args []string) (basenameOptions, []string, error) {
	var o basenameOptions
	fs := getopt.NewFlagSet("basename", basenameUsage, env.Stderr)
	fs.BoolVar(&o.multiple, "a", false, "every operand is a name")
	fs.BoolVar(&o.multiple, "multiple", false, "as -a")
	fs.StringVar(&o.suffix, "s", "", "remove this suffix (implies -a)")
	fs.StringVar(&o.suffix, "suffix", "", "as -s")
	fs.BoolVar(&o.zero, "z", false, "end each name with NUL")
	fs.BoolVar(&o.zero, "zero", false, "as -z")
	operands, err := getopt.Parse(fs, args, basenameBools, "s")
	if err != nil {
		return o, nil, err
	}
	o.multiple = o.multiple || o.suffix != ""
	return checkBasenameOperands(env, o, operands)
}

// checkBasenameOperands is the names to print: at least one, and without
// -a a second one is the suffix and a third is too many.
func checkBasenameOperands(env *coreutils.Env, o basenameOptions, operands []string) (basenameOptions, []string, error) {
	switch {
	case len(operands) == 0:
		return o, nil, missingOperand(env, "basename")
	case o.multiple:
		return o, operands, nil
	case len(operands) > 2:
		return o, nil, extraOperand(env, "basename", operands[2])
	case len(operands) == 2:
		o.suffix = operands[1]
	}
	return o, operands[:1], nil
}

// dirnameTool prints each path without its last component.
type dirnameTool struct{}

// Run prints the directory part of each operand.
func (dirnameTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	var zero bool
	fs := getopt.NewFlagSet("dirname", dirnameUsage, env.Stderr)
	fs.BoolVar(&zero, "z", false, "end each name with NUL")
	fs.BoolVar(&zero, "zero", false, "as -z")
	operands, err := getopt.Parse(fs, args, "z", "")
	if err == nil && len(operands) == 0 {
		err = missingOperand(env, "dirname")
	}
	if err != nil {
		return getopt.ExitStatus(err)
	}
	for _, op := range operands {
		writeLine(env.Stdout, dirName(op), zero)
	}
	return 0
}
