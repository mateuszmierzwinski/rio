// Package cve is goregress's security regression suite (CLAUDE.md Rule 25).
//
// goregress is an SSH client that logs in to the board as root, so its
// product-class risks are an SSH client's:
//   - CVE class "host key not verified" (OpenSSH CVE-2023-48795-era downgrade and
//     every client that accepted any key): a server whose key is not the one in
//     known_hosts must be refused before a command runs.
//   - An unknown host must be refused, never trusted on first use.
//   - Unbounded output from the peer (a hostile or broken board) must not grow
//     the client's memory without limit.
//
// Every case runs against a real SSH server started in the test, on loopback.
package cve

import (
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/pem"
	"errors"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	"golang.org/x/crypto/ssh"
	"golang.org/x/crypto/ssh/knownhosts"

	"mattmierzwinski.com/rio/tools/goregress/internal/adapters/sshboard"
	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

// floodBytes is what the flooding server writes: five times the client's cap.
const floodBytes = 5 << 20

// server is a minimal SSH server: every exec or shell request answers per
// behaviour and counts what it ran.
type server struct {
	addr  string
	ran   atomic.Int32
	flood bool
}

// newKey makes an ed25519 signer.
func newKey(t *testing.T) ssh.Signer {
	t.Helper()
	_, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	s, err := ssh.NewSignerFromKey(priv)
	if err != nil {
		t.Fatal(err)
	}
	return s
}

// startServer listens on loopback with hostKey, accepting clientKey.
func startServer(t *testing.T, hostKey ssh.Signer, clientKey ssh.PublicKey, flood bool) *server {
	t.Helper()
	cfg := &ssh.ServerConfig{PublicKeyCallback: func(_ ssh.ConnMetadata, k ssh.PublicKey) (*ssh.Permissions, error) {
		if string(k.Marshal()) == string(clientKey.Marshal()) {
			return nil, nil
		}
		return nil, net.ErrClosed
	}}
	cfg.AddHostKey(hostKey)
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = l.Close() })
	s := &server{addr: l.Addr().String(), flood: flood}
	go s.serve(l, cfg)
	return s
}

// serve accepts connections until the listener closes.
func (s *server) serve(l net.Listener, cfg *ssh.ServerConfig) {
	for {
		conn, err := l.Accept()
		if err != nil {
			return
		}
		go s.handle(conn, cfg)
	}
}

// handle runs one connection's sessions.
func (s *server) handle(conn net.Conn, cfg *ssh.ServerConfig) {
	defer func() { _ = conn.Close() }()
	_, chans, reqs, err := ssh.NewServerConn(conn, cfg)
	if err != nil {
		return
	}
	go ssh.DiscardRequests(reqs)
	for nc := range chans {
		ch, requests, err := nc.Accept()
		if err != nil {
			return
		}
		go s.session(ch, requests)
	}
}

// session answers pty-req and exec/shell: it records the command, writes its
// answer (or the flood) and exits 0.
func (s *server) session(ch ssh.Channel, requests <-chan *ssh.Request) {
	defer func() { _ = ch.Close() }()
	for req := range requests {
		switch req.Type {
		case "pty-req":
			_ = req.Reply(true, nil)
		case "exec", "shell":
			_ = req.Reply(true, nil)
			s.ran.Add(1)
			s.answer(ch)
			return
		default:
			_ = req.Reply(false, nil)
		}
	}
}

// answer writes "ran\n" or the flood, then exit-status 0.
func (s *server) answer(ch ssh.Channel) {
	if s.flood {
		chunk := []byte(strings.Repeat("x", 64<<10))
		for sent := 0; sent < floodBytes; sent += len(chunk) {
			if _, err := ch.Write(chunk); err != nil {
				return
			}
		}
	} else {
		_, _ = ch.Write([]byte("ran\n"))
	}
	_, _ = ch.SendRequest("exit-status", false, ssh.Marshal(struct{ Status uint32 }{0}))
}

// clientFiles writes the client's private key and a known_hosts that names
// addr with trusted, returning their paths.
func clientFiles(t *testing.T, addr string, trusted ssh.PublicKey) (keyPath, knownPath string, pub ssh.PublicKey) {
	t.Helper()
	_, priv, _ := ed25519.GenerateKey(rand.Reader)
	block, err := ssh.MarshalPrivateKey(priv, "")
	if err != nil {
		t.Fatal(err)
	}
	dir := t.TempDir()
	keyPath, knownPath = filepath.Join(dir, "id"), filepath.Join(dir, "known_hosts")
	if err := os.WriteFile(keyPath, pem.EncodeToMemory(block), 0o600); err != nil {
		t.Fatal(err)
	}
	line := knownhosts.Line([]string{knownhosts.Normalize(addr)}, trusted)
	if err := os.WriteFile(knownPath, []byte(line+"\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	signer, _ := ssh.NewSignerFromKey(priv)
	return keyPath, knownPath, signer.PublicKey()
}

// boardFor connects a regress.Board to the server at addr with the files.
func boardFor(addr, keyPath, knownPath string) regress.Board {
	return sshboard.New(sshboard.Config{Addr: addr, User: "root", KeyPath: keyPath, KnownHosts: knownPath})
}

// setup starts a server with hostKey and a client that trusts trusted.
func setup(t *testing.T, hostKey ssh.Signer, trusted ssh.PublicKey, flood bool) (*server, regress.Board) {
	t.Helper()
	// The client key is made before the server so the server can accept it;
	// the address is only known after, so known_hosts is rewritten below.
	_, priv, _ := ed25519.GenerateKey(rand.Reader)
	signer, _ := ssh.NewSignerFromKey(priv)
	srv := startServer(t, hostKey, signer.PublicKey(), flood)
	block, _ := ssh.MarshalPrivateKey(priv, "")
	dir := t.TempDir()
	keyPath, knownPath := filepath.Join(dir, "id"), filepath.Join(dir, "known_hosts")
	_ = os.WriteFile(keyPath, pem.EncodeToMemory(block), 0o600)
	line := knownhosts.Line([]string{knownhosts.Normalize(srv.addr)}, trusted)
	_ = os.WriteFile(knownPath, []byte(line+"\n"), 0o600)
	return srv, boardFor(srv.addr, keyPath, knownPath)
}

func ctx(t *testing.T) context.Context {
	c, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	t.Cleanup(cancel)
	return c
}

// TestTheRightHostKeyRunsTheCommand is the control: without it, a refusal
// below could be a broken client rather than a working check.
func TestTheRightHostKeyRunsTheCommand(t *testing.T) {
	host := newKey(t)
	srv, b := setup(t, host, host.PublicKey(), false)
	out, err := b.Run(ctx(t), "echo")
	if err != nil || out.Stdout != "ran\n" || srv.ran.Load() != 1 {
		t.Fatalf("Run = %+v, %v (ran %d); want the command run once", out, err, srv.ran.Load())
	}
}

// TestAMismatchedHostKeyIsRefusedBeforeAnyCommand: a server presenting a key
// other than the known one (an impostor on the board's address) gets nothing.
func TestAMismatchedHostKeyIsRefusedBeforeAnyCommand(t *testing.T) {
	srv, b := setup(t, newKey(t), newKey(t).PublicKey(), false)
	_, err := b.Run(ctx(t), "reboot")
	var keyErr *knownhosts.KeyError
	if err == nil || !errors.As(err, &keyErr) || srv.ran.Load() != 0 {
		t.Fatalf("err = %v, ran %d; want a host-key error and nothing run", err, srv.ran.Load())
	}
}

// TestAnUnknownHostIsNotTrustedOnFirstUse: a known_hosts that does not name
// the address at all refuses too (no trust-on-first-use).
func TestAnUnknownHostIsNotTrustedOnFirstUse(t *testing.T) {
	host := newKey(t)
	srv := startServer(t, host, newKey(t).PublicKey(), false)
	keyPath, knownPath, _ := clientFiles(t, "127.0.0.1:1", host.PublicKey())
	_, err := boardFor(srv.addr, keyPath, knownPath).Run(ctx(t), "reboot")
	if err == nil || srv.ran.Load() != 0 {
		t.Fatalf("err = %v, ran %d; want a refusal and nothing run", err, srv.ran.Load())
	}
}

// TestAFloodingPeerIsBoundedOnATerminal: 5 MiB of output on a terminal leaves
// at most the client's 1 MiB cap in memory.
func TestAFloodingPeerIsBoundedOnATerminal(t *testing.T) {
	host := newKey(t)
	_, b := setup(t, host, host.PublicKey(), true)
	screen, _ := b.RunTerminal(ctx(t), "flood", nil)
	if len(screen) > 1<<20 {
		t.Fatalf("screen holds %d bytes, want at most %d", len(screen), 1<<20)
	}
	if len(screen) == 0 {
		t.Fatal("screen is empty: the flood never arrived, so the bound was not tested")
	}
}
