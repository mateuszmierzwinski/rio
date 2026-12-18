package sshd

import (
	"errors"
	"io"
	"os/exec"
)

// ExecRunner runs a shell program as the session's process.
type ExecRunner struct {
	Shell string   // the program, e.g. /bin/sh
	Dir   string   // its working directory (the login's home)
	Env   []string // the environment every session starts with
}

// Run starts the shell and waits for it. Standard input is copied by a
// goroutine Run does not wait for: it blocks reading the client until the
// client sends more or closes the channel, which can be after the shell has
// exited (exec.Cmd with a non-file Stdin would wait for it, and the session
// would never end). The goroutine ends when the channel is closed.
func (r ExecRunner) Run(args, env []string, stdin io.Reader, stdout, stderr io.Writer) int {
	cmd := r.command(args, env)
	cmd.Stdout, cmd.Stderr = stdout, stderr
	in, err := cmd.StdinPipe()
	if err == nil {
		err = cmd.Start()
	}
	if err != nil {
		_, _ = io.WriteString(stderr, "sshd: "+err.Error()+"\n")
		return 127
	}
	go func() { // feeds the client's input to the shell; ends with the channel
		_, _ = io.Copy(in, stdin)
		_ = in.Close()
	}()
	return exitCode(cmd.Wait())
}

// exitCode is a finished command's status (127 when it could not run).
func exitCode(err error) int {
	if err == nil {
		return 0
	}
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		return exit.ExitCode()
	}
	return 127
}
