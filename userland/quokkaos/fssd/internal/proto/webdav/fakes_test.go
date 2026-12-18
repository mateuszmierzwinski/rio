package webdav

import (
	"bufio"
	"context"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// fakeShare is one share of the fake directory: a temp dir, and the users
// it is granted to with their permission.
type fakeShare struct {
	dir   string
	perms map[string]fsys.Perm
}

// fakeDirectory serves shares from temp dirs through the real localfs.
type fakeDirectory struct {
	shares map[string]fakeShare
}

func (d *fakeDirectory) Shares(_ context.Context, who auth.Principal, _ shares.Protocol) ([]shares.View, error) {
	var out []shares.View
	for name, s := range d.shares {
		if p, ok := s.perms[who.User]; ok {
			out = append(out, shares.View{Name: name, Perm: p})
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

func (d *fakeDirectory) Open(_ context.Context, who auth.Principal, _ shares.Protocol, name string) (fsys.Tree, error) {
	s, ok := d.shares[name]
	if !ok {
		return nil, shares.ErrNoShare
	}
	p, ok := s.perms[who.User]
	if !ok {
		return nil, shares.ErrNoShare
	}
	return localfs.New(s.dir, p)
}

func (d *fakeDirectory) Boot(context.Context) (fsys.Tree, error) {
	return nil, shares.ErrNoShare
}

// fakeAuth knows fixed passwords; a user in locked answers ErrLocked.
type fakeAuth struct {
	mu     sync.Mutex
	users  map[string]string
	locked map[string]bool
	calls  int
}

func (a *fakeAuth) Password(_ context.Context, user, password, _ string) (auth.Principal, error) {
	a.mu.Lock()
	defer a.mu.Unlock()
	a.calls++
	if a.locked[user] {
		return auth.Principal{}, auth.ErrLocked
	}
	if p, ok := a.users[user]; ok && p == password {
		return auth.Principal{User: user}, nil
	}
	return auth.Principal{}, auth.ErrDenied
}

func (a *fakeAuth) S3Key(context.Context, string, string) (auth.Principal, auth.Secret, error) {
	return auth.Principal{}, nil, auth.ErrDenied
}

func (a *fakeAuth) S3Failed(context.Context, string, string) {}

// davTest is a real server on 127.0.0.1:0 over four shares:
//
//	docs    alice rw, bob rw
//	media   alice ro
//	private bob rw (not alice's)
//	other   alice rw
type davTest struct {
	t      *testing.T
	base   string
	host   string
	dirs   map[string]string
	auth   *fakeAuth
	client *http.Client
}

// result is a response with its body read.
type result struct {
	code int
	hdr  http.Header
	body string
}

func newDAV(t *testing.T, cfg Config) *davTest {
	t.Helper()
	d := &davTest{t: t, dirs: map[string]string{}, client: &http.Client{Timeout: 10 * time.Second}}
	dir := &fakeDirectory{shares: map[string]fakeShare{}}
	grants := map[string]map[string]fsys.Perm{
		"docs":    {"alice": fsys.PermWrite, "bob": fsys.PermWrite},
		"media":   {"alice": fsys.PermRead},
		"private": {"bob": fsys.PermWrite},
		"other":   {"alice": fsys.PermWrite},
	}
	for name, perms := range grants {
		p := filepath.Join(t.TempDir(), name)
		if err := os.Mkdir(p, 0o755); err != nil {
			t.Fatal(err)
		}
		d.dirs[name] = p
		dir.shares[name] = fakeShare{dir: p, perms: perms}
	}
	d.auth = &fakeAuth{users: map[string]string{"alice": "pw-alice", "bob": "pw-bob"}, locked: map[string]bool{"mallory": true}}
	d.start(cfg, dir)
	return d
}

// start runs Serve until the test ends, and checks it returns.
func (d *davTest) start(cfg Config, dir shares.Directory) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		d.t.Fatal(err)
	}
	d.host = ln.Addr().String()
	d.base = "http://" + d.host + cfg.Prefix
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- New(cfg, Deps{Directory: dir, Auth: d.auth}).Serve(ctx, ln) }()
	d.t.Cleanup(func() {
		cancel()
		select {
		case err := <-done:
			if err != nil {
				d.t.Errorf("Serve: %v", err)
			}
		case <-time.After(10 * time.Second):
			d.t.Error("Serve did not return after cancel")
		}
	})
}

// file writes a file straight into a share's directory.
func (d *davTest) file(share, name, content string) {
	d.t.Helper()
	p := filepath.Join(d.dirs[share], filepath.FromSlash(name))
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		d.t.Fatal(err)
	}
	if err := os.WriteFile(p, []byte(content), 0o644); err != nil {
		d.t.Fatal(err)
	}
}

// read is a file's content straight from a share's directory ("" + false if missing).
func (d *davTest) read(share, name string) (string, bool) {
	b, err := os.ReadFile(filepath.Join(d.dirs[share], filepath.FromSlash(name)))
	return string(b), err == nil
}

// as sends a request as user (password "pw-<user>"); headers as "K: V".
func (d *davTest) as(user, method, path, body string, headers ...string) result {
	d.t.Helper()
	req, err := http.NewRequest(method, d.base+path, strings.NewReader(body))
	if err != nil {
		d.t.Fatal(err)
	}
	if body == "" {
		req.Body = http.NoBody
	}
	if user != "" {
		req.SetBasicAuth(user, "pw-"+user)
	}
	for _, h := range headers {
		if h == "" {
			continue
		}
		k, v, _ := strings.Cut(h, ":")
		req.Header.Add(strings.TrimSpace(k), strings.TrimSpace(v))
	}
	return d.send(req)
}

// do is as alice.
func (d *davTest) do(method, path, body string, headers ...string) result {
	d.t.Helper()
	return d.as("alice", method, path, body, headers...)
}

func (d *davTest) send(req *http.Request) result {
	d.t.Helper()
	resp, err := d.client.Do(req)
	if err != nil {
		d.t.Fatal(err)
	}
	defer func() { _ = resp.Body.Close() }()
	b, _ := io.ReadAll(resp.Body)
	return result{code: resp.StatusCode, hdr: resp.Header, body: string(b)}
}

// raw writes a request verbatim on a new connection and returns the
// status code (0 if the server closed without answering).
func (d *davTest) raw(request string) (int, string) {
	d.t.Helper()
	c, err := net.DialTimeout("tcp", d.host, 5*time.Second)
	if err != nil {
		d.t.Fatal(err)
	}
	defer func() { _ = c.Close() }()
	_ = c.SetDeadline(time.Now().Add(10 * time.Second))
	if _, err := io.WriteString(c, request); err != nil {
		return 0, ""
	}
	resp, err := http.ReadResponse(bufio.NewReader(c), nil)
	if err != nil {
		return 0, ""
	}
	defer func() { _ = resp.Body.Close() }()
	b, _ := io.ReadAll(resp.Body)
	return resp.StatusCode, string(b)
}

// basicAlice is alice's Authorization header value.
const basicAlice = "Basic YWxpY2U6cHctYWxpY2U="

func (d *davTest) want(r result, code int, what string) {
	d.t.Helper()
	if r.code != code {
		d.t.Fatalf("%s: status %d, want %d; body %q", what, r.code, code, r.body)
	}
}
