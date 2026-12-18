package sshd

import (
	"context"
	"net"
	"sync"

	"golang.org/x/crypto/ssh"
)

// Server accepts SSH connections and runs a shell for each session.
type Server struct {
	config     *ssh.ServerConfig
	runner     Runner
	log        Logger
	subsystems map[string]Subsystem
}

// New returns a server with the host key and the keys allowed to log in.
func New(hostKey ssh.Signer, authorized []ssh.PublicKey, runner Runner, log Logger) *Server {
	cfg := &ssh.ServerConfig{PublicKeyCallback: keyChecker(authorized), MaxAuthTries: 6, ServerVersion: "SSH-2.0-QuokkaOS"}
	cfg.AddHostKey(hostKey)
	return &Server{config: cfg, runner: runner, log: log, subsystems: map[string]Subsystem{}}
}

// WithSubsystem offers a subsystem (sftp) to sessions under name.
func (s *Server) WithSubsystem(name string, sub Subsystem) *Server {
	s.subsystems[name] = sub
	return s
}

// Serve accepts connections on l until ctx ends, each handled on its own
// goroutine; it waits for them to finish before returning.
func (s *Server) Serve(ctx context.Context, l net.Listener) error {
	go func() { // closes the listener when ctx ends, which ends Accept below
		<-ctx.Done()
		_ = l.Close()
	}()
	var wg sync.WaitGroup
	defer wg.Wait()
	for {
		conn, err := l.Accept()
		if err != nil {
			if ctx.Err() != nil {
				return nil
			}
			return err
		}
		wg.Add(1)
		go func() { // one connection: handshake, then its sessions; done when the client leaves
			defer wg.Done()
			s.handle(conn)
		}()
	}
}

// handle runs one connection: the handshake, then each session channel.
func (s *Server) handle(conn net.Conn) {
	defer func() { _ = conn.Close() }()
	sc, chans, reqs, err := ssh.NewServerConn(conn, s.config)
	if err != nil {
		s.log.Printf("sshd: %s refused: %v", conn.RemoteAddr(), err)
		return
	}
	defer func() { _ = sc.Close() }()
	s.log.Printf("sshd: %s logged in as %s with key %s", conn.RemoteAddr(), sc.User(), sc.Permissions.Extensions["fingerprint"])
	go ssh.DiscardRequests(reqs) // global requests (keep-alives): ends when the connection closes
	var wg sync.WaitGroup
	defer wg.Wait()
	for nc := range chans {
		if nc.ChannelType() != "session" {
			_ = nc.Reject(ssh.UnknownChannelType, "only sessions are offered")
			continue
		}
		ch, chReqs, err := nc.Accept()
		if err != nil {
			continue
		}
		wg.Add(1)
		go func() { // one session: runs until its shell exits
			defer wg.Done()
			s.session(ch, chReqs)
		}()
	}
}
