package sysinfo

import (
	"context"
	"errors"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// whoamiTool prints the effective user's name, as GNU whoami.
type whoamiTool struct{}

func (whoamiTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	return printEffectiveUser(env, "whoami", args)
}

// lognameTool prints the user's name. GNU's reads the login name from
// utmp; minikern keeps no utmp, so this prints the effective user's name,
// as whoami does, which is the login name for everyone who has not su'd.
type lognameTool struct{}

func (lognameTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	return printEffectiveUser(env, "logname", args)
}

// printEffectiveUser is whoami and logname: no operands, the effective
// uid's name, status 1 when /etc/passwd does not name it.
func printEffectiveUser(env *coreutils.Env, name string, args []string) int {
	fs := getopt.NewFlagSet(name, name, env.Stderr)
	operands, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 0 {
		return extraOperand(env, name, operands[0])
	}
	euid := env.Sys.IDs().EUID
	user, ok := nameOfUID(coreutils.Users(env), euid)
	if !ok {
		return coreutils.Report(env, name, errors.New("cannot find name for user ID "+strconv.Itoa(euid)))
	}
	return emit(env, name, user+"\n")
}

// groupsTool prints the groups of the process, or of each USER as
// "USER : group group", as GNU groups.
type groupsTool struct{}

func (groupsTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("groups", "groups [USER]...", env.Stderr)
	users, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(users) == 0 {
		return printGroupNames(env, "", processIdentity(env.Sys.IDs()))
	}
	status := 0
	for _, name := range users {
		who, err := userIdentity(env, name)
		if err != nil {
			status = coreutils.Report(env, "groups", errors.New(coreutils.QuoteAlways(name)+": "+coreutils.ErrText(err)))
			continue
		}
		status = max(status, printGroupNames(env, name+" : ", who))
	}
	return status
}

// printGroupNames prints prefix and the identity's group names.
func printGroupNames(env *coreutils.Env, prefix string, who identity) int {
	words, status := idWords(env, "groups", groupList(who), groupID, true)
	return max(emit(env, "groups", prefix+strings.Join(words, " ")+"\n"), status)
}
