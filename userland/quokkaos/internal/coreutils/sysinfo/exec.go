package sysinfo

import (
	"errors"
	"io/fs"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Exit statuses of a command that runs another, as env and nohup use them.
const (
	statusCannotRun = 126 // found, but not executable
	statusNotFound  = 127
)

// defaultPath is where a command is looked for when PATH is unset, as
// execvp's default.
const defaultPath = "/bin:/usr/bin"

// findProgram is where name is to be executed from: name itself when it
// holds a slash, otherwise the first executable file name in one of path's
// directories. Only absolute directories are searched: an empty element
// (or "."), which execvp reads as the working directory, is skipped, so a
// relative program planted where the user stands is never run by accident.
// The error is EACCES when a file was found but none was executable,
// ENOENT when none was found.
func findProgram(fsys coreutils.FS, name, path string) (string, error) {
	if strings.Contains(name, "/") {
		return name, checkExecutable(fsys, name)
	}
	denied := false
	for _, dir := range strings.Split(path, ":") {
		if !strings.HasPrefix(dir, "/") {
			continue
		}
		candidate := strings.TrimSuffix(dir, "/") + "/" + name
		err := checkExecutable(fsys, candidate)
		if err == nil {
			return candidate, nil
		}
		denied = denied || errors.Is(err, syscall.EACCES)
	}
	if denied {
		return "", syscall.EACCES
	}
	return "", syscall.ENOENT
}

// checkExecutable is nil when p is a file someone may execute, EACCES when
// it is a directory or has no execute bit, and Stat's error otherwise.
func checkExecutable(fsys coreutils.FS, p string) error {
	fi, err := fsys.Stat(p)
	if err != nil {
		return coreutils.CleanErr(err)
	}
	if fi.IsDir() || fi.Mode()&fs.ModePerm&0o111 == 0 {
		return syscall.EACCES
	}
	return nil
}

// runProgram finds command[0] on path and executes it with environ, as env
// and nohup end; it returns only when that fails (or on the fake machine,
// with 0). A failure is reported as "name: 'command': reason", with 127
// when nothing was found and 126 when it could not be executed.
func runProgram(env *coreutils.Env, name string, command, environ []string, path string) int {
	prog, err := findProgram(env.FS, command[0], path)
	if err == nil {
		err = env.Sys.Exec(prog, command, environ)
	}
	if err == nil {
		return 0
	}
	coreutils.Report(env, name, errors.New(coreutils.QuoteAlways(command[0])+": "+coreutils.ErrText(err)))
	if errors.Is(err, syscall.ENOENT) {
		return statusNotFound
	}
	return statusCannotRun
}
