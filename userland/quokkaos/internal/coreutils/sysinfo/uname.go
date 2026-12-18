package sysinfo

import (
	"context"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	unameUsage = "uname [-asnrvmpio]"
	// unknownField is what uname prints for a field the system cannot tell.
	unknownField = "unknown"
	// operatingSystem is -o's answer.
	operatingSystem = "QuokkaOS"
)

// unameFlags are uname's fields in the order it prints them: the short
// option, the long one and its help.
var unameFlags = [...][3]string{
	{"s", "kernel-name", "print the kernel name"},
	{"n", "nodename", "print the network node hostname"},
	{"r", "kernel-release", "print the kernel release"},
	{"v", "kernel-version", "print the kernel version"},
	{"m", "machine", "print the machine hardware name"},
	{"p", "processor", "print the processor type (unknown)"},
	{"i", "hardware-platform", "print the hardware platform (unknown)"},
	{"o", "operating-system", "print the operating system"},
}

// unameTool prints facts about the machine, as GNU uname: -s alone by
// default, -a everything but the processor and platform when unknown.
type unameTool struct{}

func (unameTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("uname", unameUsage, env.Stderr)
	var chosen [len(unameFlags)]bool
	for i, f := range unameFlags {
		fs.BoolVar(&chosen[i], f[0], false, f[2])
		fs.BoolVar(&chosen[i], f[1], false, f[2])
	}
	all := fs.Bool("a", false, "print all information")
	fs.BoolVar(all, "all", false, "same as -a")
	operands, err := getopt.Parse(fs, args, "asnrvmpio", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		return extraOperand(env, "uname", operands[0])
	}
	u, err := env.Sys.Uname()
	if err != nil {
		return coreutils.Report(env, "uname", err)
	}
	fields := unameFields(u)
	return emit(env, "uname", strings.Join(selectFields(fields[:], chosen[:], *all), " ")+"\n")
}

// unameFields is every field's value, in unameFlags' order.
func unameFields(u coreutils.Uname) [len(unameFlags)]string {
	return [...]string{u.Sysname, u.Nodename, u.Release, u.Version, u.Machine, unknownField, unknownField,
		operatingSystem}
}
