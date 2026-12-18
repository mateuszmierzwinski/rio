// Package sshboard is the regress.Board port over SSH: commands and terminal
// sessions on the board through QuokkaOS's sshd.
package sshboard

import (
	"bytes"
	"context"
	"errors"
	"net"
	"os"
	"time"

	"golang.org/x/crypto/ssh"
	"golang.org/x/crypto/ssh/knownhosts"

	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

// dialTimeout bounds the TCP connect and SSH handshake of one call.
const dialTimeout = 10 * time.Second

// Config says where the board is and how to log in.
type Config struct {
	Addr       string // host:port of the board's sshd
	User       string // the login (root on the board)
	KeyPath    string // private key file, read at every dial and dropped
	KnownHosts string // known_hosts file the board's host key is checked against
}

// board is the regress.Board over SSH. It keeps no connection and no key
// between calls: each call dials, so a reboot between calls costs nothing,
// and the private key never outlives the dial (CLAUDE.md Rule 22).
type board struct {
	cfg Config
}

// New returns the Board for cfg.
func New(cfg Config) regress.Board { return &board{cfg: cfg} }

// Run runs command and returns its output and exit status. A command that
// ran and exited non-zero is a result, not an error.
func (b *board) Run(ctx context.Context, command string) (regress.CommandResult, error) {
	client, err := b.dial(ctx)
	if err != nil {
		return regress.CommandResult{}, err
	}
	defer func() { _ = client.Close() }()
	sess, err := client.NewSession()
	if err != nil {
		return regress.CommandResult{}, err
	}
	defer func() { _ = sess.Close() }()
	var stdout, stderr bytes.Buffer
	sess.Stdout, sess.Stderr = &stdout, &stderr
	code, err := exitCode(runWithContext(ctx, sess, command))
	return regress.CommandResult{Stdout: stdout.String(), Stderr: stderr.String(), ExitCode: code}, err
}

// dial connects and authenticates; the key is parsed here and not kept.
func (b *board) dial(ctx context.Context) (*ssh.Client, error) {
	cfg, err := b.clientConfig()
	if err != nil {
		return nil, err
	}
	d := net.Dialer{Timeout: dialTimeout}
	conn, err := d.DialContext(ctx, "tcp", b.cfg.Addr)
	if err != nil {
		return nil, err
	}
	_ = conn.SetDeadline(time.Now().Add(dialTimeout))
	c, chans, reqs, err := ssh.NewClientConn(conn, b.cfg.Addr, cfg)
	if err != nil {
		_ = conn.Close() // the handshake error is the one worth returning
		return nil, err
	}
	_ = conn.SetDeadline(time.Time{})
	return ssh.NewClient(c, chans, reqs), nil
}

// clientConfig reads the key and the known hosts for one dial.
func (b *board) clientConfig() (*ssh.ClientConfig, error) {
	pem, err := os.ReadFile(b.cfg.KeyPath)
	if err != nil {
		return nil, err
	}
	signer, err := ssh.ParsePrivateKey(pem)
	clear(pem)
	if err != nil {
		return nil, err
	}
	hostKeys, err := knownhosts.New(b.cfg.KnownHosts)
	if err != nil {
		return nil, err
	}
	return &ssh.ClientConfig{
		User:            b.cfg.User,
		Auth:            []ssh.AuthMethod{ssh.PublicKeys(signer)},
		HostKeyCallback: hostKeys,
		Timeout:         dialTimeout,
	}, nil
}

// runWithContext runs command on sess, closing the session if ctx ends first.
func runWithContext(ctx context.Context, sess *ssh.Session, command string) error {
	done := make(chan error, 1) // buffered: the goroutine never blocks after a cancel
	go func() { done <- sess.Run(command) }()
	select {
	case err := <-done:
		return err
	case <-ctx.Done():
		_ = sess.Close() // ends the run; the context error is the answer
		return ctx.Err()
	}
}

// exitCode turns sess.Run's error into an exit status: an ExitError carries
// the program's status; any other error is the transport's and is returned.
func exitCode(err error) (int, error) {
	var exit *ssh.ExitError
	switch {
	case err == nil:
		return 0, nil
	case errors.As(err, &exit):
		return exit.ExitStatus(), nil
	default:
		return -1, err
	}
}
