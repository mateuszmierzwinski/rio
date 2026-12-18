package ftp

import (
	"context"
	"fmt"
	"io"
	"net"
	"net/textproto"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// fakeShare is one share: a directory and each user's permission on it.
type fakeShare struct {
	dir  string
	perm map[string]fsys.Perm
}

// fakeDirectory serves shares from t.TempDir() directories through localfs.
type fakeDirectory struct {
	mu     sync.Mutex // protects shares
	shares map[string]fakeShare
}

func (d *fakeDirectory) Shares(_ context.Context, who auth.Principal, proto shares.Protocol) ([]shares.View, error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	var out []shares.View
	for name, s := range d.shares {
		if p := s.perm[who.User]; p > fsys.PermNone && proto == shares.FTP {
			out = append(out, shares.View{Name: name, Perm: p})
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

func (d *fakeDirectory) Open(_ context.Context, who auth.Principal, proto shares.Protocol, name string) (fsys.Tree, error) {
	d.mu.Lock()
	s, ok := d.shares[name]
	d.mu.Unlock()
	p := s.perm[who.User]
	if !ok || p == fsys.PermNone || proto != shares.FTP {
		return nil, shares.ErrNoShare
	}
	return localfs.New(s.dir, p)
}

func (d *fakeDirectory) Boot(context.Context) (fsys.Tree, error) {
	return nil, shares.ErrNoShare
}

// fakeAuth knows fixed users; "locked" is always locked out, "broken"
// makes the authenticator fail.
type fakeAuth struct {
	calls    atomic.Int64
	mu       sync.Mutex // protects lastFrom
	lastFrom string
}

var testUsers = map[string]string{"alice": "wonderland", "bob": "builder"}

func (a *fakeAuth) Password(_ context.Context, user, password, from string) (auth.Principal, error) {
	a.calls.Add(1)
	a.mu.Lock()
	a.lastFrom = from
	a.mu.Unlock()
	switch {
	case user == "locked":
		return auth.Principal{}, auth.ErrLocked
	case user == "broken":
		return auth.Principal{}, fmt.Errorf("db at /var/lib/secret.db: %w", os.ErrPermission)
	case testUsers[user] != "" && testUsers[user] == password:
		return auth.Principal{User: user}, nil
	}
	return auth.Principal{}, auth.ErrDenied
}

func (a *fakeAuth) S3Key(context.Context, string, string) (auth.Principal, auth.Secret, error) {
	return auth.Principal{}, nil, auth.ErrDenied
}

func (a *fakeAuth) S3Failed(context.Context, string, string) {}

// testEnv is a running server over three shares:
// pub (alice rw, bob ro), docs (alice ro), private (bob rw).
type testEnv struct {
	addr   string
	root   string
	dirs   map[string]string
	auth   *fakeAuth
	dir    *fakeDirectory
	cancel context.CancelFunc
	done   chan error
}

// fastConfig is a Config whose delays suit tests.
func fastConfig() Config {
	return Config{FailDelay: time.Millisecond, DataTimeout: 5 * time.Second}
}

// startServer runs Serve on 127.0.0.1:0 until the test ends, then checks
// it returned nil after ctx was cancelled.
func startServer(t *testing.T, cfg Config) *testEnv {
	t.Helper()
	e := newTestEnv(t)
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	e.addr, e.cancel, e.done = ln.Addr().String(), cancel, make(chan error, 1)
	srv := New(cfg, Deps{Directory: e.dir, Auth: e.auth})
	go func() { e.done <- srv.Serve(ctx, ln) }()
	t.Cleanup(func() { e.stop(t) })
	return e
}

// newTestEnv makes the share directories and the fakes.
func newTestEnv(t *testing.T) *testEnv {
	root := t.TempDir()
	e := &testEnv{root: root, dirs: map[string]string{}, auth: &fakeAuth{}}
	perms := map[string]map[string]fsys.Perm{
		"pub":     {"alice": fsys.PermWrite, "bob": fsys.PermRead},
		"docs":    {"alice": fsys.PermRead},
		"private": {"bob": fsys.PermWrite},
	}
	e.dir = &fakeDirectory{shares: map[string]fakeShare{}}
	for name, p := range perms {
		dir := filepath.Join(root, "shares", name)
		if err := os.MkdirAll(dir, 0o755); err != nil {
			t.Fatal(err)
		}
		e.dirs[name] = dir
		e.dir.shares[name] = fakeShare{dir: dir, perm: p}
	}
	return e
}

// stop cancels Serve and waits for it.
func (e *testEnv) stop(t *testing.T) {
	e.cancel()
	select {
	case err := <-e.done:
		if err != nil {
			t.Errorf("Serve returned %v", err)
		}
	case <-time.After(10 * time.Second):
		t.Error("Serve did not return after cancel")
	}
}

// writeFile puts a file into a share directory directly.
func (e *testEnv) writeFile(t *testing.T, share, name, body string) {
	t.Helper()
	p := filepath.Join(e.dirs[share], name)
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, []byte(body), 0o644); err != nil {
		t.Fatal(err)
	}
}

// readFile reads a file from a share directory directly.
func (e *testEnv) readFile(t *testing.T, share, name string) string {
	t.Helper()
	b, err := os.ReadFile(filepath.Join(e.dirs[share], name))
	if err != nil {
		t.Fatalf("read %s/%s: %v", share, name, err)
	}
	return string(b)
}

// client is a minimal FTP client over textproto.
type client struct {
	t   *testing.T
	raw net.Conn
	c   *textproto.Conn
}

// dial connects and reads the 220 greeting.
func dial(t *testing.T, addr string) *client {
	t.Helper()
	raw, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatal(err)
	}
	_ = raw.SetDeadline(time.Now().Add(20 * time.Second))
	c := &client{t: t, raw: raw, c: textproto.NewConn(raw)}
	t.Cleanup(func() { _ = c.c.Close() })
	c.read(220)
	return c
}

// send writes one command and returns the reply, whatever its code.
func (c *client) send(format string, args ...any) (int, string) {
	c.t.Helper()
	if err := c.c.PrintfLine(format, args...); err != nil {
		c.t.Fatalf("send %q: %v", format, err)
	}
	return c.readAny()
}

// readAny reads one (possibly multi-line) reply.
func (c *client) readAny() (int, string) {
	c.t.Helper()
	code, msg, err := c.c.ReadResponse(0)
	if err != nil {
		c.t.Fatalf("read reply: %v", err)
	}
	return code, msg
}

// read reads one reply and checks its code.
func (c *client) read(want int) string {
	c.t.Helper()
	code, msg := c.readAny()
	if code != want {
		c.t.Fatalf("reply %d %q; want %d", code, msg, want)
	}
	return msg
}

// expect sends a command and checks the reply code.
func (c *client) expect(want int, format string, args ...any) string {
	c.t.Helper()
	code, msg := c.send(format, args...)
	if code != want {
		c.t.Fatalf("%s: reply %d %q; want %d", strings.Fields(format)[0], code, msg, want)
	}
	return msg
}

// login signs in.
func (c *client) login(user, pass string) {
	c.t.Helper()
	c.expect(331, "USER %s", user)
	c.expect(230, "PASS %s", pass)
}

// epsv prepares an extended passive data connection and dials it.
func (c *client) epsv() net.Conn {
	c.t.Helper()
	msg := c.expect(229, "EPSV")
	i, j := strings.Index(msg, "(|||"), strings.LastIndex(msg, "|)")
	port, err := strconv.Atoi(msg[i+4 : j])
	if err != nil {
		c.t.Fatalf("EPSV reply %q", msg)
	}
	return c.dialData(fmt.Sprintf("127.0.0.1:%d", port))
}

// pasv prepares a passive data connection and dials it.
func (c *client) pasv() net.Conn {
	c.t.Helper()
	return c.dialData(pasvAddr(c.t, c.expect(227, "PASV")))
}

// pasvAddr is the address a 227 reply names.
func pasvAddr(t *testing.T, msg string) string {
	t.Helper()
	i, j := strings.Index(msg, "("), strings.Index(msg, ")")
	var h [6]int
	if _, err := fmt.Sscanf(msg[i+1:j], "%d,%d,%d,%d,%d,%d", &h[0], &h[1], &h[2], &h[3], &h[4], &h[5]); err != nil {
		t.Fatalf("PASV reply %q", msg)
	}
	return fmt.Sprintf("%d.%d.%d.%d:%d", h[0], h[1], h[2], h[3], h[4]<<8|h[5])
}

// dialData dials a data address.
func (c *client) dialData(addr string) net.Conn {
	c.t.Helper()
	d, err := net.DialTimeout("tcp", addr, 5*time.Second)
	if err != nil {
		c.t.Fatalf("dial data %s: %v", addr, err)
	}
	_ = d.SetDeadline(time.Now().Add(20 * time.Second))
	return d
}

// download runs a command that sends data (RETR, LIST, NLST, MLSD) over
// EPSV and returns the bytes; the final reply must be 226.
func (c *client) download(format string, args ...any) string {
	c.t.Helper()
	d := c.epsv()
	defer func() { _ = d.Close() }()
	c.expect(150, format, args...)
	b, err := io.ReadAll(d)
	if err != nil {
		c.t.Fatalf("read data: %v", err)
	}
	c.read(226)
	return string(b)
}

// upload runs a command that receives data (STOR, APPE) over EPSV and
// returns the final reply code.
func (c *client) upload(body string, format string, args ...any) int {
	c.t.Helper()
	d := c.epsv()
	c.expect(150, format, args...)
	if _, err := io.WriteString(d, body); err != nil {
		c.t.Fatalf("write data: %v", err)
	}
	_ = d.Close()
	code, _ := c.readAny()
	return code
}

// raw writes bytes on the control connection as they are.
func (c *client) rawWrite(s string) {
	c.t.Helper()
	if _, err := io.WriteString(c.raw, s); err != nil {
		c.t.Fatalf("raw write: %v", err)
	}
}

// closedByServer reports whether the server closed the control connection.
func (c *client) closedByServer() bool {
	_ = c.raw.SetReadDeadline(time.Now().Add(5 * time.Second))
	for {
		if _, err := c.c.ReadLine(); err != nil {
			return !isTimeout(err)
		}
	}
}
