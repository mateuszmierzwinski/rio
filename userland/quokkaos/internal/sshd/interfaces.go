// Package sshd is QuokkaOS's SSH server: public-key logins only (an
// authorized_keys file), and each session runs the system shell — `sh -i`
// for a login, `sh -c <command>` for `ssh host command`. A session that asks
// for a terminal gets a pseudo-terminal (minikern has them since 2026-12-15)
// and the shell edits its own lines; one that does not runs over pipes.
package sshd

import "io"

// Runner starts the shell for one session and returns its exit status.
type Runner interface {
	// Run runs the shell with args (["-i"] or ["-c", command]) and env,
	// wired to the session's streams, until it exits.
	Run(args, env []string, stdin io.Reader, stdout, stderr io.Writer) int
	// RunOnTerminal runs the shell on a new pseudo-terminal, relaying the
	// session's streams and sizes, until it exits; Hangup closing ends it
	// as a dropped line ends a terminal session.
	RunOnTerminal(args, env []string, t TerminalSession) int
}

// Logger records connections and refusals (never key material).
type Logger interface {
	Printf(format string, args ...any)
}

// Subsystem serves an SSH subsystem (sftp) over a session's channel.
type Subsystem interface {
	Serve(rw io.ReadWriter) error
}
