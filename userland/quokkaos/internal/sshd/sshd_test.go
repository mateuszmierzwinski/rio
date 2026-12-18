package sshd

import (
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"errors"
	"io"
	"log"
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"golang.org/x/crypto/ssh"
)

// rig is a server on a loopback port and a client key it accepts.
type rig struct {
	addr   string
	client ssh.Signer
	stop   func()
}

func newRig(t *testing.T) rig {
	t.Helper()
	host, err := LoadOrCreateHostKey(filepath.Join(t.TempDir(), "etc", "ssh_host_ed25519_key"))
	if err != nil {
		t.Fatal(err)
	}
	client := signer(t)
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	srv := New(host, []ssh.PublicKey{client.PublicKey()}, ExecRunner{Shell: "/bin/sh", Dir: t.TempDir()}, log.New(os.Stderr, "", 0))
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1) // buffered: Serve's result is read once, after cancel
	go func() { done <- srv.Serve(ctx, l) }()
	return rig{addr: l.Addr().String(), client: client, stop: func() {
		cancel()
		if err := <-done; err != nil {
			t.Log(err) // Serve ends with the listener's close error
		}
	}}
}

func signer(t *testing.T) ssh.Signer {
	t.Helper()
	_, priv, _ := ed25519.GenerateKey(rand.Reader)
	s, err := ssh.NewSignerFromKey(priv)
	if err != nil {
		t.Fatal(err)
	}
	return s
}

func dial(addr string, key ssh.Signer) (*ssh.Client, error) {
	return ssh.Dial("tcp", addr, &ssh.ClientConfig{User: "root", Auth: []ssh.AuthMethod{ssh.PublicKeys(key)},
		HostKeyCallback: ssh.InsecureIgnoreHostKey()}) // #nosec G106 -- a test against its own throwaway server
}

func TestExecRunsTheShellAndReportsItsStatus(t *testing.T) {
	r := newRig(t)
	defer r.stop()
	c, err := dial(r.addr, r.client)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = c.Close() }()
	s, _ := c.NewSession()
	out, err := s.Output("echo hello; exit 3")
	var exit *ssh.ExitError
	if string(out) != "hello\n" || !errors.As(err, &exit) || exit.ExitStatus() != 3 {
		t.Fatalf("out %q err %v", out, err)
	}
}

func TestAnInteractiveShellReadsTheClientsInput(t *testing.T) {
	r := newRig(t)
	defer r.stop()
	c, err := dial(r.addr, r.client)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = c.Close() }()
	s, _ := c.NewSession()
	s.Stdin = strings.NewReader("echo from-stdin\nexit 0\n")
	var out strings.Builder
	s.Stdout = &out
	if err := s.Shell(); err != nil {
		t.Fatal(err)
	}
	if err := s.Wait(); err != nil || !strings.Contains(out.String(), "from-stdin") {
		t.Fatalf("out %q err %v", out.String(), err)
	}
}

func TestUnknownKeysAreRefused(t *testing.T) {
	r := newRig(t)
	defer r.stop()
	if c, err := dial(r.addr, signer(t)); err == nil {
		_ = c.Close()
		t.Fatal("a key not in authorized_keys logged in")
	}
}

func TestHostKeyIsCreatedOnceAndKept(t *testing.T) {
	path := filepath.Join(t.TempDir(), "k")
	a, err := LoadOrCreateHostKey(path)
	if err != nil {
		t.Fatal(err)
	}
	b, _ := LoadOrCreateHostKey(path)
	if string(a.PublicKey().Marshal()) != string(b.PublicKey().Marshal()) {
		t.Fatal("the host key changed between starts")
	}
	if fi, _ := os.Stat(path); fi.Mode().Perm() != 0o600 {
		t.Fatalf("host key mode %v", fi.Mode())
	}
}

func TestAuthorizedKeysParsing(t *testing.T) {
	k := signer(t)
	path := filepath.Join(t.TempDir(), "authorized_keys")
	line := string(ssh.MarshalAuthorizedKey(k.PublicKey()))
	if err := os.WriteFile(path, []byte("# comment\n\n"+line), 0o600); err != nil {
		t.Fatal(err)
	}
	if keys, err := AuthorizedKeys(path); err != nil || len(keys) != 1 {
		t.Fatalf("%v %v", keys, err)
	}
	if err := os.WriteFile(path, []byte("# nothing\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	if _, err := AuthorizedKeys(path); !errors.Is(err, ErrNoKeys) {
		t.Fatalf("an empty file: %v", err)
	}
}

func TestOnlySafeEnvironmentPassesThrough(t *testing.T) {
	env := appendEnv(nil, ssh.Marshal(envRequest{Name: "LD_PRELOAD", Value: "/x.so"}))
	env = appendEnv(env, ssh.Marshal(envRequest{Name: "LANG", Value: "C"}))
	if len(env) != 1 || env[0] != "LANG=C" {
		t.Fatalf("env %v", env)
	}
}

// TestSFTPSubsystemIsOfferedOnlyWhenConfigured checks the subsystem request
// path: an unknown subsystem is refused, a configured one is looked up.
func TestSFTPSubsystemIsOfferedOnlyWhenConfigured(t *testing.T) {
	srv := New(signer(t), nil, ExecRunner{Shell: "/bin/sh"}, log.New(os.Stderr, "", 0))
	if srv.subsystemFor(ssh.Marshal(subsystemRequest{Name: "sftp"})) != nil {
		t.Fatal("sftp offered without being configured")
	}
	srv.WithSubsystem("sftp", stubSubsystem{})
	if srv.subsystemFor(ssh.Marshal(subsystemRequest{Name: "sftp"})) == nil || srv.subsystemFor([]byte{1}) != nil {
		t.Fatal("the configured subsystem is not found, or a malformed request is")
	}
}

// stubSubsystem serves nothing.
type stubSubsystem struct{}

func (stubSubsystem) Serve(io.ReadWriter) error { return nil }

func TestATerminalSessionRunsTheShellOnAPseudoTerminal(t *testing.T) {
	if f, err := os.OpenFile("/dev/ptmx", os.O_RDWR, 0); err != nil {
		t.Skipf("no pseudo-terminals here: %v", err)
	} else {
		_ = f.Close()
	}
	r := newRig(t)
	defer r.stop()
	c, err := dial(r.addr, r.client)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = c.Close() }()
	s, _ := c.NewSession()
	if err := s.RequestPty("xterm", 30, 100, ssh.TerminalModes{}); err != nil {
		t.Fatalf("terminal refused: %v", err)
	}
	if err := s.WindowChange(40, 120); err != nil {
		t.Fatalf("window change: %v", err)
	}
	s.Stdin = strings.NewReader("[ -t 0 ] && echo $((6*7)); stty size; exit 0\n")
	var out strings.Builder
	s.Stdout = &out
	if err := s.Shell(); err != nil {
		t.Fatal(err)
	}
	if err := s.Wait(); err != nil || !strings.Contains(out.String(), "42") {
		t.Fatalf("out %q err %v", out.String(), err)
	}
}

func TestAWindowChangeWithoutATerminalIsRefused(t *testing.T) {
	r := newRig(t)
	defer r.stop()
	c, err := dial(r.addr, r.client)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = c.Close() }()
	s, _ := c.NewSession()
	ok, err := s.SendRequest("window-change", true, ssh.Marshal(windowChange{Cols: 80, Rows: 24}))
	if err != nil || ok {
		t.Fatalf("window-change without a terminal: ok %v err %v", ok, err)
	}
}

func TestSizeOfClampsAndDefaults(t *testing.T) {
	cases := []struct {
		rows, cols uint32
		want       WindowSize
	}{
		{24, 80, WindowSize{24, 80}}, {0, 0, WindowSize{24, 80}}, {1 << 20, 132, WindowSize{65535, 132}},
	}
	for _, c := range cases {
		if got := sizeOf(c.rows, c.cols); got != c.want {
			t.Errorf("sizeOf(%d, %d) = %+v, want %+v", c.rows, c.cols, got, c.want)
		}
	}
}

func BenchmarkSizeOf(b *testing.B) {
	for b.Loop() {
		sizeOf(40, 120)
	}
}
