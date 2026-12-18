package sysinfo

import (
	"context"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// statusNohupFailure is nohup's own failure, as GNU's 125.
const statusNohupFailure = 125

// nohupOutPerm is nohup.out's mode when nohup creates it, as GNU's.
const nohupOutPerm = 0o600

// nohupTool runs a command immune to hangups: SIGHUP is ignored (which the
// exec'd program keeps), a terminal standard output (and standard error
// with it) is appended to nohup.out, or $HOME/nohup.out when that cannot
// be opened, and then the command is found on PATH and executed.
//
// Limitation: GNU nohup also reopens a terminal standard input from
// /dev/null; coreutils.System has no port for that, so the input is left
// as it is.
type nohupTool struct{}

func (nohupTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	if len(args) > 0 && args[0] == "--" {
		args = args[1:]
	}
	if len(args) == 0 {
		return usageFail(env, "nohup", "missing operand", statusNohupFailure)
	}
	env.Sys.IgnoreHangup()
	if _, err := env.Sys.TTYName(); err == nil {
		if status := redirectToNohupOut(env); status != 0 {
			return status
		}
	}
	path, ok := lookupEnv(env.Environ, "PATH")
	if !ok {
		path = defaultPath
	}
	return runProgram(env, "nohup", args, env.Environ, path)
}

// redirectToNohupOut makes nohup.out (or $HOME/nohup.out) the standard
// output and standard error, saying so on the terminal first, as GNU does;
// it is 0, or statusNohupFailure when no file could be opened.
func redirectToNohupOut(env *coreutils.Env) int {
	file, ok := chooseNohupOut(env)
	if !ok {
		return statusNohupFailure
	}
	nohupSay(env, "ignoring input and appending output to "+coreutils.QuoteAlways(file))
	if err := env.Sys.RedirectOutput(file); err != nil {
		nohupOpenFailed(env, file, err)
		return statusNohupFailure
	}
	return 0
}

// chooseNohupOut is the first of nohupOutCandidates that can be opened for
// appending (creating it), and whether there was one; when there was
// none, each failure is reported, as GNU reports them.
func chooseNohupOut(env *coreutils.Env) (string, bool) {
	candidates := nohupOutCandidates(env.Environ)
	errs := make([]error, 0, len(candidates))
	for _, file := range candidates {
		err := openForAppend(env, file)
		if err == nil {
			return file, true
		}
		errs = append(errs, err)
	}
	for i, err := range errs {
		nohupOpenFailed(env, candidates[i], err)
	}
	return "", false
}

// openForAppend opens file as nohup opens nohup.out (creating it, mode
// 0600) and closes it again: whether the redirection can succeed is known
// before the message about it is printed, while standard error is still
// the terminal.
func openForAppend(env *coreutils.Env, file string) error {
	f, err := env.FS.OpenFile(file, os.O_WRONLY|os.O_CREATE|os.O_APPEND, nohupOutPerm)
	if err != nil {
		return err
	}
	return f.Close()
}

// nohupOpenFailed reports a nohup.out that could not be opened.
func nohupOpenFailed(env *coreutils.Env, file string, err error) {
	nohupSay(env, "failed to open "+coreutils.QuoteAlways(file)+": "+coreutils.ErrText(err))
}

// nohupSay prints "nohup: msg" to standard error.
func nohupSay(env *coreutils.Env, msg string) {
	_, _ = env.Stderr.Write([]byte("nohup: " + msg + "\n"))
}
