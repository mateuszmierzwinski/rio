package fileops

import (
	"context"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// linkTool is link(1): link(2) on exactly two operands.
type linkTool struct{}

// unlinkTool is unlink(1): unlink(2) on exactly one operand, never a
// directory.
type unlinkTool struct{}

// Run makes the hard link.
func (linkTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	operands, status := exactOperands(env, "link", "link FILE1 FILE2", args, 2)
	if operands == nil {
		return status
	}
	if err := env.FS.Link(operands[0], operands[1]); err != nil {
		return fail(env, "link", "cannot create link "+coreutils.QuoteAlways(operands[1])+" to", operands[0], err)
	}
	return 0
}

// Run removes the name.
func (unlinkTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	operands, status := exactOperands(env, "unlink", "unlink FILE", args, 1)
	if operands == nil {
		return status
	}
	p := operands[0]
	fi, err := env.FS.Lstat(p)
	if err == nil && fi.IsDir() {
		err = syscall.EISDIR
	}
	if err == nil {
		err = env.FS.Remove(p)
	}
	if err != nil {
		return fail(env, "unlink", "cannot unlink", p, err)
	}
	return 0
}

// exactOperands reads a command that takes no options and exactly n
// operands; nil operands mean it was refused, with the status to return.
func exactOperands(env *coreutils.Env, name, usage string, args []string, n int) ([]string, int) {
	fs := getopt.NewFlagSet(name, usage, env.Stderr)
	operands, err := getopt.Parse(fs, args, "", "")
	switch {
	case err != nil:
		return nil, getopt.ExitStatus(err)
	case len(operands) < n:
		return nil, usageFail(env, name, missingAfter(lastOf(operands)))
	case len(operands) > n:
		return nil, usageFail(env, name, "extra operand "+coreutils.QuoteAlways(operands[n]))
	}
	return operands, 0
}

// lastOf is the last operand, "" when there is none.
func lastOf(operands []string) string {
	if len(operands) == 0 {
		return ""
	}
	return operands[len(operands)-1]
}
