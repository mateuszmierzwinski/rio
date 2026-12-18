package api

import (
	"bytes"
	"encoding/json"
	"errors"
	"io"
	"log/slog"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"testing/fstest"

	"mattmierzwinski.com/rio/lib/go/sealed"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/authn"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config/configtest"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// plainHasher is "h:"+password: the tests need no bcrypt.
type plainHasher struct{}

func (plainHasher) Hash(p string) (string, error) { return "h:" + p, nil }
func (plainHasher) Compare(h, p string) error {
	if h != "h:"+p {
		return errors.New("mismatch")
	}
	return nil
}

// oneDrive is a single mounted drive at dir, plus an unmounted one.
type oneDrive struct{ dir string }

func (o oneDrive) List() ([]drives.Volume, error) {
	return []drives.Volume{
		{Name: "sda1", FSType: "xfs", Label: "DATA", UUID: "data", MountPoint: o.dir},
		{Name: "sdb1", FSType: "xfs", Label: "SPARE", UUID: "spare"},
	}, nil
}
func (oneDrive) Mount(drives.Volume, string, bool) error { return drives.ErrPermission }
func (oneDrive) Unmount(string) error                    { return drives.ErrBusy }

// fakeStatus reports every protocol running.
type fakeStatus struct{}

func (fakeStatus) Status() map[shares.Protocol]supervisor.Status {
	return map[shares.Protocol]supervisor.Status{shares.FTP: {State: supervisor.StateRunning, Port: 21}}
}

// nopApplier ignores settings.
type nopApplier struct{}

func (nopApplier) Apply(map[shares.Protocol]config.ProtocolConfig) {}

// localTrees is the real Tree.
type localTrees struct{}

func (localTrees) New(dir string, perm fsys.Perm) (fsys.Tree, error) { return localfs.New(dir, perm) }

// memJournal keeps uploads in memory.
type memJournal struct{}

func (memJournal) Load() ([]uploads.Record, error) { return nil, nil }
func (memJournal) Save([]uploads.Record) error     { return nil }

type harness struct {
	t    *testing.T
	h    http.Handler
	root string
	repo *configtest.Memory
}

var testWeb = fstest.MapFS{
	"app.html":             {Data: []byte("<!DOCTYPE html><title>app</title>")},
	"login.html":           {Data: []byte("<!DOCTYPE html><title>login</title>")},
	"static/css/a.css":     {Data: []byte("body{}")},
	"static/js/app.js":     {Data: []byte("export {}")},
	"static/secret.go":     {Data: []byte("package x")},
	"static/img/icons.svg": {Data: []byte("<svg/>")},
}

func newHarness(t *testing.T) *harness {
	t.Helper()
	root := t.TempDir()
	_ = os.MkdirAll(filepath.Join(root, "media", "sub"), 0o755)
	_ = os.WriteFile(filepath.Join(root, "media", "a.txt"), []byte("hello world"), 0o600)
	repo := configtest.New(config.Document{})
	box, _ := sealed.New(bytes.Repeat([]byte{7}, 32))
	acct := accounts.New(repo, plainHasher{}, box)
	a, _ := authn.New(acct, plainHasher{}, authn.SystemClock(), authn.DefaultPolicy())
	drv := drives.New(oneDrive{dir: root}, repo, "/volumes")
	dir := sharecfg.NewDirectory(repo, drv, localTrees{})
	p := uploads.DefaultPolicy()
	p.ChunkSize = 4
	up, _ := uploads.New(dir, memJournal{}, authn.SystemClock(), p)
	h, err := NewRouter(Deps{
		Accounts: acct, Auth: a, Sessions: sessions.New(authn.SystemClock(), sessions.DefaultPolicy()),
		Shares: sharecfg.New(repo, drv, localTrees{}), Protocols: protocols.New(repo, nopApplier{}, []int{8070}),
		Status: fakeStatus{}, Drives: drv, Files: files.New(dir, 1<<20), Uploads: up, Web: testWeb,
		Log: slog.New(slog.NewTextHandler(io.Discard, nil)), ChunkSize: 4,
	})
	if err != nil {
		t.Fatal(err)
	}
	return &harness{t: t, h: h, root: root, repo: repo}
}

// call sends a request with the CSRF header and the given cookie.
func (h *harness) call(method, path, cookie string, body any) *httptest.ResponseRecorder {
	var r io.Reader
	if body != nil {
		b, _ := json.Marshal(body)
		r = bytes.NewReader(b)
	}
	req := httptest.NewRequest(method, path, r)
	req.Header.Set("X-FSSD", "1")
	if cookie != "" {
		req.AddCookie(&http.Cookie{Name: sessionCookie, Value: cookie})
	}
	rec := httptest.NewRecorder()
	h.h.ServeHTTP(rec, req)
	return rec
}

// raw sends a prepared request.
func (h *harness) raw(req *http.Request) *httptest.ResponseRecorder {
	rec := httptest.NewRecorder()
	h.h.ServeHTTP(rec, req)
	return rec
}

// cookieOf is the session cookie a response set.
func cookieOf(rec *httptest.ResponseRecorder) string {
	for _, c := range rec.Result().Cookies() {
		if c.Name == sessionCookie {
			return c.Value
		}
	}
	return ""
}

// admin runs setup and answers the administrator's session.
func (h *harness) admin() string {
	rec := h.call(http.MethodPost, "/api/setup", "", credentialsRequest{Name: "admin", Password: "password1"})
	if rec.Code != http.StatusCreated {
		h.t.Fatalf("setup: %d %s", rec.Code, rec.Body)
	}
	return cookieOf(rec)
}

// user creates a user and signs them in.
func (h *harness) user(adminCookie, name string) string {
	rec := h.call(http.MethodPost, "/api/users", adminCookie, userCreateRequest{credentialsRequest: credentialsRequest{Name: name, Password: "password1"}})
	if rec.Code != http.StatusCreated {
		h.t.Fatalf("create %s: %d %s", name, rec.Code, rec.Body)
	}
	return h.login(name, "password1")
}

func (h *harness) login(name, pw string) string {
	rec := h.call(http.MethodPost, "/api/session", "", credentialsRequest{Name: name, Password: pw})
	if rec.Code != http.StatusOK {
		h.t.Fatalf("login %s: %d %s", name, rec.Code, rec.Body)
	}
	return cookieOf(rec)
}

// share creates share "media" on the drive with grants.
func (h *harness) share(adminCookie string, grants map[string]string) {
	rec := h.call(http.MethodPost, "/api/shares", adminCookie, shareBody{Name: "media", Drive: "data", Path: "media",
		Protocols: []string{"http"}, Grants: grants})
	if rec.Code != http.StatusCreated {
		h.t.Fatalf("share: %d %s", rec.Code, rec.Body)
	}
}

// decode reads a JSON response.
func decode[T any](t *testing.T, rec *httptest.ResponseRecorder) T {
	t.Helper()
	var v T
	if err := json.Unmarshal(rec.Body.Bytes(), &v); err != nil {
		t.Fatalf("decode %q: %v", rec.Body.String(), err)
	}
	return v
}

// expect fails unless rec has status.
func expect(t *testing.T, rec *httptest.ResponseRecorder, status int) {
	t.Helper()
	if rec.Code != status {
		t.Fatalf("status %d, want %d: %s", rec.Code, status, strings.TrimSpace(rec.Body.String()))
	}
}
