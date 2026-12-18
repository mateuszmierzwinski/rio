package sysinfo

import (
	"context"
	"errors"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const hostnameUsage = "hostname [-s|-f|-d] | hostname [-F FILE] | hostname NAME"

// hostnameTool prints or sets the machine's name, as net-tools' hostname:
// NAME (or -F FILE's first line that is no comment) sets it; otherwise it
// is printed, -s up to the first dot, -d after it, -f whole (there is no
// resolver to ask for a fuller name).
type hostnameTool struct{}

func (hostnameTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseHostnameArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 1 {
		return extraOperand(env, "hostname", operands[1])
	}
	if o.file != "" {
		return setHostnameFromFile(env, o.file)
	}
	if len(operands) == 1 {
		return setHostname(env, operands[0])
	}
	u, err := env.Sys.Uname()
	if err != nil {
		return coreutils.Report(env, "hostname", err)
	}
	return emit(env, "hostname", hostnamePart(u.Nodename, o)+"\n")
}

// parseHostnameArgs reads -s -d -f -F FILE and the operands.
func parseHostnameArgs(env *coreutils.Env, args []string) (hostnameOptions, []string, error) {
	var o hostnameOptions
	fs := getopt.NewFlagSet("hostname", hostnameUsage, env.Stderr)
	fs.BoolVar(&o.short, "s", false, "the short name, up to the first dot")
	fs.BoolVar(&o.short, "short", false, "same as -s")
	fs.BoolVar(&o.domain, "d", false, "the domain, after the first dot")
	fs.BoolVar(&o.domain, "domain", false, "same as -d")
	fs.BoolVar(&o.full, "f", false, "the full name")
	fs.BoolVar(&o.full, "fqdn", false, "same as -f")
	fs.BoolVar(&o.full, "long", false, "same as -f")
	fs.StringVar(&o.file, "F", "", "set the name from FILE")
	fs.StringVar(&o.file, "file", "", "same as -F")
	operands, err := getopt.Parse(fs, args, "sdf", "F")
	return o, operands, err
}

// setHostnameFromFile sets the name to FILE's first line that is not a
// comment.
func setHostnameFromFile(env *coreutils.Env, file string) int {
	data, err := coreutils.ReadFile(env, file)
	if err != nil {
		return coreutils.ReportFile(env, "hostname", file, coreutils.CleanErr(err))
	}
	name, ok := firstNameLine(string(data))
	if !ok {
		return coreutils.ReportFile(env, "hostname", file, errors.New("no host name in file"))
	}
	return setHostname(env, name)
}

// setHostname changes the machine's name; refused, it says root is needed.
func setHostname(env *coreutils.Env, name string) int {
	err := env.Sys.SetHostname(name)
	switch {
	case err == nil:
		return 0
	case errors.Is(err, syscall.EPERM):
		return coreutils.Report(env, "hostname", errors.New("you must be root to change the host name"))
	}
	return coreutils.Report(env, "hostname", err)
}
