// sshd — QuokkaOS's SSH server: public-key logins from an authorized_keys
// file, each session running the system shell (internal/sshd).
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"net"
	"os"
	"os/signal"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/sftp"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/sshd"
)

var (
	addr       = flag.String("addr", ":22", "listen address")
	hostKey    = flag.String("host-key", "/etc/ssh/ssh_host_ed25519_key", "host key (created, ed25519, 0600, when missing)")
	authorized = flag.String("authorized-keys", "/root/.ssh/authorized_keys", "public keys allowed to log in")
	shellPath  = flag.String("shell", "/bin/sh", "the shell each session runs")
	home       = flag.String("home", "/root", "the sessions' working directory and HOME")
	sftpOn     = flag.Bool("sftp", true, "offer the sftp subsystem (file transfer, as root, under the same keys)")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "QuokkaOS SSH server: public-key logins, each session runs the shell; sftp for file transfer.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	logger := log.New(os.Stderr, "", log.LstdFlags)
	if err := run(logger); err != nil {
		logger.Printf("sshd: %v", err)
		os.Exit(1)
	}
}

// run loads the keys, listens and serves until SIGTERM or SIGINT.
func run(logger *log.Logger) error {
	signer, err := sshd.LoadOrCreateHostKey(*hostKey)
	if err != nil {
		return fmt.Errorf("host key: %w", err)
	}
	keys, err := sshd.AuthorizedKeys(*authorized)
	if err != nil {
		return fmt.Errorf("%s: %w", *authorized, err)
	}
	l, err := net.Listen("tcp", *addr)
	if err != nil {
		return err
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	env := []string{"HOME=" + *home, "PATH=/bin:/sbin:/usr/bin", "SHELL=" + *shellPath, "USER=root", "LOGNAME=root"}
	runner := sshd.ExecRunner{Shell: *shellPath, Dir: *home, Env: env}
	logger.Printf("sshd: listening on %s, %d key(s) allowed", l.Addr(), len(keys))
	server := sshd.New(signer, keys, runner, logger)
	if *sftpOn {
		server.WithSubsystem("sftp", sftp.New(osfs.SFTPFiles{}, *home, logger))
	}
	return server.Serve(ctx, l)
}
