// The panel and HTTP file access, attacked (CLAUDE.md Rule 25). Product
// class: a self-hosted file server's web panel (Nextcloud, Synology DSM,
// FileBrowser, MinIO console, Seafile): the classes their CVEs fall in —
// setup replay, session fixation, CSRF, IDOR on files and uploads, path
// traversal (encoded, backslash, reserved area), stored XSS through served
// files and file names, brute force, upload abuse, slowloris, missing
// headers, secret leakage, broken admin checks — each as an attacker would
// try it, black-box over real HTTP.
package cve

import (
	"bufio"
	"bytes"
	"fmt"
	"io/fs"
	"net"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/test/stack"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/web"
)

// world is a panel with alice (granted "private") and bob (granted nothing
// there), and a file outside every share.
type world struct {
	s            *stack.Stack
	admin, alice *stack.Client
	bob          *stack.Client
	aliceS3      stack.S3
	adminS3      stack.S3
}

func newWorld(t *testing.T) world {
	s := stack.New(t)
	admin, setup := s.Admin()
	alice, a := s.User(admin, "alice")
	bob, _ := s.User(admin, "bob")
	s.MakeShare(admin, "private", "private", map[string]string{"alice": "write"})
	s.MakeShare(admin, "public", "public", map[string]string{"alice": "read", "bob": "write"})
	_ = os.WriteFile(filepath.Join(s.Data, "private", "diary.txt"), []byte("alice's diary"), 0o600)
	_ = os.WriteFile(filepath.Join(s.Data, "outside-secret.txt"), []byte("TOP-SECRET-OUTSIDE"), 0o600)
	return world{s: s, admin: admin, alice: alice, bob: bob, aliceS3: a.S3, adminS3: setup.S3}
}

func status(c *stack.Client, method, path string, body any) int {
	return c.JSON(method, path, body, nil)
}

// ── Setup replay (first-run takeover) ────────────────────────────────────

func TestSetupCannotBeReplayed(t *testing.T) {
	w := newWorld(t)
	for _, c := range []*stack.Client{w.s.Client(), w.bob} {
		if st := status(c, http.MethodPost, "/api/setup", stack.Credentials{Name: "evil", Password: "evil-password"}); st != http.StatusConflict {
			t.Fatalf("setup replay answered %d", st)
		}
	}
	if st := status(w.s.Client(), http.MethodPost, "/api/session", stack.Credentials{Name: "evil", Password: "evil-password"}); st != http.StatusUnauthorized {
		t.Fatal("replayed setup created an account")
	}
}

// ── Session fixation and session handling ────────────────────────────────

func TestSessionFixation(t *testing.T) {
	w := newWorld(t)
	attacker := w.s.Login("bob", "bob-password")
	planted := attacker.Cookie()
	victim := w.s.Client()
	u, _ := url.Parse(w.s.URL)
	victim.HC.Jar.SetCookies(u, []*http.Cookie{{Name: "fssd_session", Value: planted, Path: "/"}})
	if st := status(victim, http.MethodPost, "/api/session", stack.Credentials{Name: "alice", Password: "alice-password"}); st != http.StatusOK {
		t.Fatal("login")
	}
	if victim.Cookie() == planted {
		t.Fatal("the planted token survived sign-in")
	}
	var me struct{ User string }
	attacker.JSON(http.MethodGet, "/api/session", nil, &me)
	if me.User == "alice" {
		t.Fatal("the attacker's token now belongs to the victim")
	}
}

func TestForgedAndDeletedUserSessions(t *testing.T) {
	w := newWorld(t)
	forged := w.s.Client()
	u, _ := url.Parse(w.s.URL)
	forged.HC.Jar.SetCookies(u, []*http.Cookie{{Name: "fssd_session", Value: strings.Repeat("A", 43), Path: "/"}})
	if st := status(forged, http.MethodGet, "/api/session", nil); st != http.StatusUnauthorized {
		t.Fatal("forged token accepted")
	}
	if st := status(w.admin, http.MethodDelete, "/api/users/bob", nil); st != http.StatusOK {
		t.Fatal("delete")
	}
	if st := status(w.bob, http.MethodGet, "/api/files", nil); st != http.StatusUnauthorized {
		t.Fatal("a deleted user's session still works")
	}
}

// ── CSRF ─────────────────────────────────────────────────────────────────

func TestCSRF(t *testing.T) {
	w := newWorld(t)
	attempts := []struct{ method, path, body string }{
		{http.MethodPost, "/api/users", `{"name":"evil","password":"evil-password","admin":true}`},
		{http.MethodPost, "/api/files/private/delete", `{"path":"diary.txt"}`},
		{http.MethodPost, "/api/session", `{"name":"alice","password":"alice-password"}`},
		{http.MethodPut, "/files/private/x.txt", `x`},
		{http.MethodPost, "/api/uploads", `{"share":"private","path":"x","size":1}`},
	}
	bad := []map[string]string{
		{"X-FSSD": ""},
		{"Origin": "http://evil.example"},
		{"Origin": "null"},
		{"Referer": "http://evil.example/form"},
		{"X-FSSD": "", "Content-Type": "text/plain"},
	}
	for _, a := range attempts {
		for _, h := range bad {
			c := w.admin
			if strings.Contains(a.path, "private") || a.path == "/api/uploads" {
				c = w.alice
			}
			if resp, _ := c.Request(a.method, a.path, h, strings.NewReader(a.body)); resp.StatusCode != http.StatusForbidden {
				t.Errorf("%s %s with %v: %d", a.method, a.path, h, resp.StatusCode)
			}
		}
	}
	if _, err := os.Stat(filepath.Join(w.s.Data, "private", "diary.txt")); err != nil {
		t.Fatal("a cross-site request deleted a file")
	}
}

// ── IDOR: other users' shares and uploads ────────────────────────────────

func TestIDORShares(t *testing.T) {
	w := newWorld(t)
	resp, body := w.bob.Request(http.MethodGet, "/files/private/diary.txt", nil, nil)
	if resp.StatusCode != http.StatusNotFound || bytes.Contains(body, []byte("diary")) {
		t.Fatalf("bob read alice's file: %d", resp.StatusCode)
	}
	for _, p := range []string{"/api/files/private", "/api/files/PRIVATE"} {
		if st := status(w.bob, http.MethodGet, p, nil); st != http.StatusNotFound {
			t.Errorf("%s: %d", p, st)
		}
	}
	if st := status(w.bob, http.MethodPost, "/api/files/private/delete", map[string]string{"path": "diary.txt"}); st != http.StatusNotFound {
		t.Fatal("bob deleted in alice's share")
	}
	if resp, _ := w.bob.Request(http.MethodPut, "/files/private/planted.txt", nil, strings.NewReader("x")); resp.StatusCode != http.StatusNotFound {
		t.Fatal("bob wrote into alice's share")
	}
	if st := status(w.bob, http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": "p", "size": 1}); st != http.StatusNotFound {
		t.Fatal("bob began an upload in alice's share")
	}
	// alice has read only on public: no writes there.
	if st := status(w.alice, http.MethodPost, "/api/files/public/mkdir", map[string]string{"path": "x"}); st != http.StatusForbidden {
		t.Fatal("a read grant wrote")
	}
	// An administrator has no implicit access to files.
	if resp, _ := w.admin.Request(http.MethodGet, "/files/private/diary.txt", nil, nil); resp.StatusCode != http.StatusNotFound {
		t.Fatal("admin read a share without a grant")
	}
}

func TestIDORUploadIDs(t *testing.T) {
	w := newWorld(t)
	var up struct{ ID string }
	if st := w.alice.JSON(http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": "a.bin", "size": 4}, &up); st != http.StatusCreated {
		t.Fatal("begin")
	}
	for _, try := range []func() int{
		func() int { return status(w.bob, http.MethodGet, "/api/uploads/"+up.ID, nil) },
		func() int {
			r, _ := w.bob.Request(http.MethodPut, "/api/uploads/"+up.ID, map[string]string{"Content-Range": "bytes 0-3/4"}, strings.NewReader("evil"))
			return r.StatusCode
		},
		func() int { return status(w.bob, http.MethodPost, "/api/uploads/"+up.ID+"/complete", nil) },
		func() int { return status(w.bob, http.MethodDelete, "/api/uploads/"+up.ID, nil) },
		func() int { return status(w.bob, http.MethodGet, "/api/uploads/AAAAAAAAAAAAAAAAAAAAAA", nil) },
	} {
		if st := try(); st != http.StatusNotFound {
			t.Errorf("bob on alice's upload: %d", st)
		}
	}
	if len(up.ID) < 22 {
		t.Fatal("upload ids are guessable")
	}
}

// ── Path traversal ───────────────────────────────────────────────────────

func TestPathTraversalDownloads(t *testing.T) {
	w := newWorld(t)
	for _, p := range []string{
		"/files/private/../outside-secret.txt",
		"/files/private/%2e%2e/outside-secret.txt",
		"/files/private/%2E%2E%2Foutside-secret.txt",
		"/files/private/..%2foutside-secret.txt",
		"/files/private/..%5coutside-secret.txt",
		"/files/private/..\\outside-secret.txt",
		"/files/private/%2e%2e%2f%2e%2e%2fetc%2fpasswd",
		"/files/private/.fssd/tmp/x",
		"/files/private/.FSSD/stage/x",
		"/files/private/%00diary.txt",
		"/files/..%2f/outside-secret.txt",
	} {
		resp, body := w.alice.Request(http.MethodGet, p, nil, nil)
		if resp.StatusCode == http.StatusOK || bytes.Contains(body, []byte("TOP-SECRET")) {
			t.Errorf("%s: %d %q", p, resp.StatusCode, body)
		}
	}
}

func TestPathTraversalWrites(t *testing.T) {
	w := newWorld(t)
	for _, p := range []string{"../escape.txt", "a/../../escape.txt", `..\escape.txt`, ".fssd/stage/x", "/../escape.txt"} {
		if st := status(w.alice, http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": p, "size": 1}); st == http.StatusCreated {
			t.Errorf("upload to %q accepted", p)
		}
		if st := status(w.alice, http.MethodPost, "/api/files/private/mkdir", map[string]string{"path": p}); st == http.StatusOK {
			t.Errorf("mkdir %q accepted", p)
		}
		if st := status(w.alice, http.MethodPost, "/api/files/private/rename", map[string]string{"from": "diary.txt", "to": p}); st == http.StatusOK {
			t.Errorf("rename to %q accepted", p)
		}
		if st := status(w.alice, http.MethodGet, "/api/files/private?path="+url.QueryEscape(p), nil); st == http.StatusOK {
			t.Errorf("list %q accepted", p)
		}
	}
	if resp, _ := w.alice.Request(http.MethodPut, "/files/private/..%2fescape.txt", nil, strings.NewReader("x")); resp.StatusCode == http.StatusCreated {
		t.Fatal("encoded traversal PUT accepted")
	}
	if _, err := os.Stat(filepath.Join(w.s.Data, "escape.txt")); err == nil {
		t.Fatal("a file was written outside the share")
	}
	if st := status(w.alice, http.MethodPost, "/api/files/private/delete", map[string]string{"path": ""}); st == http.StatusOK {
		t.Fatal("the share root was deleted")
	}
}

func TestDirectoryPickerTraversal(t *testing.T) {
	w := newWorld(t)
	if st := status(w.admin, http.MethodGet, "/api/drives/"+stack.DriveID+"/dirs?path="+url.QueryEscape("../../.."), nil); st == http.StatusOK {
		t.Fatal("directory picker escaped the drive")
	}
	sh := stack.Share{Name: "evil", Drive: stack.DriveID, Path: "../../etc", Protocols: []string{"http"}}
	if st := status(w.admin, http.MethodPost, "/api/shares", sh); st == http.StatusCreated {
		t.Fatal("a share outside the drive was accepted")
	}
}

// ── XSS ──────────────────────────────────────────────────────────────────

var htmlSinks = regexp.MustCompile(`innerHTML|outerHTML|insertAdjacentHTML|document\.write|\beval\(|new Function\(`)

func TestNoHTMLSinksInPanelScripts(t *testing.T) {
	n := 0
	err := fs.WalkDir(web.FS(), "static/js", func(p string, d fs.DirEntry, err error) error {
		if err != nil || d.IsDir() {
			return err
		}
		n++
		b, _ := fs.ReadFile(web.FS(), p)
		if m := htmlSinks.FindString(string(b)); m != "" {
			t.Errorf("%s uses %s", p, m)
		}
		return nil
	})
	if err != nil || n < 5 {
		t.Fatalf("walked %d scripts: %v", n, err)
	}
}

func TestMarkupFileNamesStayData(t *testing.T) {
	w := newWorld(t)
	name := `<img src=x onerror=alert(1)>.txt`
	_ = os.WriteFile(filepath.Join(w.s.Data, "private", name), []byte("x"), 0o600)
	resp, body := w.alice.Request(http.MethodGet, "/api/files/private", nil, nil)
	if !strings.HasPrefix(resp.Header.Get("Content-Type"), "application/json") || bytes.Contains(body, []byte("<img")) {
		t.Fatalf("listing: %s %s", resp.Header.Get("Content-Type"), body)
	}
	resp, _ = w.alice.Request(http.MethodGet, "/files/private/"+url.PathEscape(name), nil, nil)
	if d := resp.Header.Get("Content-Disposition"); strings.ContainsAny(strings.SplitN(d, "filename*=", 2)[0], "<>") {
		t.Fatalf("markup in header: %s", d)
	}
}

func TestStoredXSSThroughServedFiles(t *testing.T) {
	w := newWorld(t)
	for name, body := range map[string]string{
		"x.html": "<script>alert(document.cookie)</script>",
		"x.svg":  `<svg xmlns="http://www.w3.org/2000/svg" onload="alert(1)"/>`,
		"x.xml":  `<html xmlns="http://www.w3.org/1999/xhtml"><script>alert(1)</script></html>`,
		"x.js":   "alert(1)",
		"x":      "<script>alert(1)</script>",
	} {
		if resp, _ := w.alice.Request(http.MethodPut, "/files/private/"+name, nil, strings.NewReader(body)); resp.StatusCode != http.StatusCreated {
			t.Fatalf("upload %s", name)
		}
		resp, _ := w.alice.Request(http.MethodGet, "/files/private/"+name, nil, nil)
		h := resp.Header
		if h.Get("Content-Type") != "application/octet-stream" || !strings.HasPrefix(h.Get("Content-Disposition"), "attachment") ||
			h.Get("X-Content-Type-Options") != "nosniff" || !strings.Contains(h.Get("Content-Security-Policy"), "sandbox") {
			t.Errorf("%s served as %v", name, h)
		}
	}
}

// ── Brute force ──────────────────────────────────────────────────────────

func TestBruteForceLockout(t *testing.T) {
	w := newWorld(t)
	c := w.s.Client()
	for range 5 {
		status(c, http.MethodPost, "/api/session", stack.Credentials{Name: "alice", Password: "guess"})
	}
	if st := status(c, http.MethodPost, "/api/session", stack.Credentials{Name: "alice", Password: "alice-password"}); st != http.StatusTooManyRequests {
		t.Fatalf("right password after 5 failures: %d", st)
	}
	for i := range 20 {
		status(c, http.MethodPost, "/api/session", stack.Credentials{Name: fmt.Sprintf("user%d", i), Password: "guess"})
	}
	if st := status(c, http.MethodPost, "/api/session", stack.Credentials{Name: "bob", Password: "bob-password"}); st != http.StatusTooManyRequests {
		t.Fatalf("20 failures from one address must lock it: %d", st)
	}
}

// ── Upload abuse ─────────────────────────────────────────────────────────

func TestChunkAbuse(t *testing.T) {
	w := newWorld(t)
	var up struct {
		ID        string
		ChunkSize int64 `json:"chunk_size"`
	}
	size := int64(20 << 20)
	if st := w.alice.JSON(http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": "big.bin", "size": size}, &up); st != http.StatusCreated {
		t.Fatal("begin")
	}
	cs := up.ChunkSize
	put := func(rng string, n int64) int {
		r, _ := w.alice.Request(http.MethodPut, "/api/uploads/"+up.ID, map[string]string{"Content-Range": rng}, bytes.NewReader(make([]byte, n)))
		return r.StatusCode
	}
	cases := map[string]int64{
		fmt.Sprintf("bytes 1-%d/%d", cs, size):          cs,     // off a chunk boundary (overlap)
		fmt.Sprintf("bytes 0-%d/%d", cs, size):          cs + 1, // longer than a chunk
		fmt.Sprintf("bytes 0-%d/%d", cs-1, size+1):      cs,     // wrong total
		fmt.Sprintf("bytes -1-%d/%d", cs-1, size):       cs,
		fmt.Sprintf("bytes %d-%d/%d", size, size, size): 1, // past the end
		"bytes 0-1/2": 2,
	}
	for rng, n := range cases {
		if st := put(rng, n); st == http.StatusOK {
			t.Errorf("%q accepted", rng)
		}
	}
	r, _ := w.alice.Request(http.MethodPut, "/api/uploads/"+up.ID, map[string]string{"Content-Range": fmt.Sprintf("bytes 0-%d/%d", cs-1, size)},
		bytes.NewReader(make([]byte, 3*cs)))
	if r.StatusCode == http.StatusOK {
		t.Fatal("a body longer than its range was stored")
	}
}

func TestUploadSizeAndCount(t *testing.T) {
	w := newWorld(t)
	if st := status(w.alice, http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": "huge", "size": int64(1) << 43}); st != http.StatusInsufficientStorage {
		t.Fatalf("an upload bigger than the free space: %d", st)
	}
	for i := range 8 {
		if st := status(w.alice, http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": fmt.Sprintf("f%d", i), "size": 1}); st != http.StatusCreated {
			t.Fatalf("upload %d: %d", i, st)
		}
	}
	if st := status(w.alice, http.MethodPost, "/api/uploads", map[string]any{"share": "private", "path": "f9", "size": 1}); st != http.StatusTooManyRequests {
		t.Fatalf("too many concurrent uploads: %d", st)
	}
}

func TestOversizedJSONBody(t *testing.T) {
	w := newWorld(t)
	big := `{"name":"` + strings.Repeat("a", 2<<20) + `","password":"x"}`
	resp, _ := w.s.Client().Request(http.MethodPost, "/api/session", map[string]string{"Content-Type": "application/json"}, strings.NewReader(big))
	if resp.StatusCode != http.StatusRequestEntityTooLarge {
		t.Fatalf("2 MiB JSON: %d", resp.StatusCode)
	}
}

// ── Slowloris ────────────────────────────────────────────────────────────

func TestSlowlorisHeadersCutOff(t *testing.T) {
	w := newWorld(t)
	conn, err := net.Dial("tcp", strings.TrimPrefix(w.s.URL, "http://"))
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = conn.Close() }()
	_, _ = conn.Write([]byte("GET /healthz HTTP/1.1\r\nHost: x\r\n"))
	start := time.Now()
	_ = conn.SetReadDeadline(time.Now().Add(15 * time.Second))
	for time.Since(start) < 15*time.Second {
		if _, err := conn.Write([]byte("X-Slow: 1\r\n")); err != nil {
			break
		}
		buf := make([]byte, 512)
		_ = conn.SetReadDeadline(time.Now().Add(time.Second))
		if n, err := conn.Read(buf); n > 0 || (err != nil && !isTimeout(err)) {
			break
		}
	}
	if time.Since(start) >= 12*time.Second {
		t.Fatal("a client trickling headers held the connection for 12 s")
	}
}

func isTimeout(err error) bool {
	ne, ok := err.(net.Error)
	return ok && ne.Timeout()
}

func TestOversizedHeadersRefused(t *testing.T) {
	w := newWorld(t)
	conn, err := net.Dial("tcp", strings.TrimPrefix(w.s.URL, "http://"))
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = conn.Close() }()
	_, _ = fmt.Fprintf(conn, "GET /healthz HTTP/1.1\r\nHost: x\r\nX-Big: %s\r\n\r\n", strings.Repeat("a", 64<<10))
	line, _ := bufio.NewReader(conn).ReadString('\n')
	if !strings.Contains(line, "431") {
		t.Fatalf("64 KiB of headers: %q", line)
	}
}

// ── Headers ──────────────────────────────────────────────────────────────

func TestSecurityHeadersPresent(t *testing.T) {
	w := newWorld(t)
	for _, p := range []string{"/", "/login", "/api/session", "/files/private/diary.txt", "/static/js/app.js", "/healthz", "/nope"} {
		resp, _ := w.alice.Request(http.MethodGet, p, nil, nil)
		h := resp.Header
		csp := h.Get("Content-Security-Policy")
		if h.Get("X-Content-Type-Options") != "nosniff" || h.Get("X-Frame-Options") != "DENY" ||
			h.Get("Referrer-Policy") != "no-referrer" || csp == "" || strings.Contains(csp, "unsafe-eval") {
			t.Errorf("%s: %v", p, h)
		}
		if strings.HasPrefix(p, "/api/") && h.Get("Cache-Control") != "no-store" {
			t.Errorf("%s cacheable", p)
		}
		if p != "/files/private/diary.txt" && strings.Contains(csp, "script-src") && !strings.Contains(csp, "script-src 'self'") {
			t.Errorf("%s CSP allows foreign scripts: %s", p, csp)
		}
		if h.Get("Access-Control-Allow-Origin") != "" {
			t.Errorf("%s grants CORS", p)
		}
	}
	resp, body := w.s.Client().Request(http.MethodGet, "/healthz", nil, nil)
	if strings.Contains(string(body), "1.") || resp.Header.Get("Server") != "" {
		t.Fatal("the version is visible anonymously")
	}
}

// ── Secret leakage ───────────────────────────────────────────────────────

func TestSecretsOnlyInCreationResponse(t *testing.T) {
	w := newWorld(t)
	secrets := []string{w.aliceS3.Secret, w.adminS3.Secret, "alice-password", "admin-password", "bob-password"}
	var seen []string
	for _, p := range []string{"/api/users", "/api/dashboard", "/api/session", "/api/shares", "/api/protocols", "/api/drives"} {
		_, body := w.admin.Request(http.MethodGet, p, nil, nil)
		seen = append(seen, string(body))
	}
	_, body := w.alice.Request(http.MethodGet, "/api/dashboard", nil, nil)
	seen = append(seen, string(body), w.s.Logs.String())
	for _, f := range []string{"config.json", "uploads.json"} {
		b, _ := os.ReadFile(filepath.Join(w.s.State, f))
		seen = append(seen, string(b))
	}
	for _, s := range secrets {
		for i, text := range seen {
			if strings.Contains(text, s) {
				t.Errorf("secret %q found in output %d", s[:4]+"…", i)
			}
		}
	}
}

func TestErrorsCarryNoPaths(t *testing.T) {
	w := newWorld(t)
	_ = os.Chmod(filepath.Join(w.s.Data, "private"), 0o000)
	defer func() { _ = os.Chmod(filepath.Join(w.s.Data, "private"), 0o755) }()
	_, body := w.alice.Request(http.MethodGet, "/api/files/private", nil, nil)
	if strings.Contains(string(body), w.s.Data) || strings.Contains(string(body), "permission denied") {
		t.Fatalf("error leaks the system: %s", body)
	}
}

// ── Broken access control: admin endpoints ───────────────────────────────

func TestAdminEndpointsRefuseUsers(t *testing.T) {
	w := newWorld(t)
	calls := []struct{ method, path string }{
		{http.MethodGet, "/api/users"}, {http.MethodPost, "/api/users"}, {http.MethodPatch, "/api/users/bob"},
		{http.MethodPut, "/api/users/admin/password"}, {http.MethodPost, "/api/users/admin/s3"}, {http.MethodDelete, "/api/users/admin"},
		{http.MethodGet, "/api/drives"}, {http.MethodPost, "/api/drives/" + stack.DriveID + "/mount"},
		{http.MethodPost, "/api/drives/" + stack.DriveID + "/unmount"}, {http.MethodPut, "/api/drives/" + stack.DriveID + "/automount"},
		{http.MethodGet, "/api/drives/" + stack.DriveID + "/dirs"},
		{http.MethodGet, "/api/shares"}, {http.MethodPost, "/api/shares"}, {http.MethodPut, "/api/shares/public"},
		{http.MethodDelete, "/api/shares/public"}, {http.MethodPut, "/api/boot"},
		{http.MethodGet, "/api/protocols"}, {http.MethodPut, "/api/protocols/ftp"},
	}
	for _, c := range calls {
		if st := status(w.bob, c.method, c.path, map[string]any{}); st != http.StatusForbidden {
			t.Errorf("bob %s %s: %d", c.method, c.path, st)
		}
		if st := status(w.s.Client(), c.method, c.path, map[string]any{}); st != http.StatusUnauthorized {
			t.Errorf("anonymous %s %s: %d", c.method, c.path, st)
		}
	}
	var d struct {
		Drives []any `json:"drives"`
	}
	w.bob.JSON(http.MethodGet, "/api/dashboard", nil, &d)
	if len(d.Drives) != 0 {
		t.Fatal("the dashboard shows drives to a user")
	}
}

func TestDemotedAdminLosesAccessAtOnce(t *testing.T) {
	w := newWorld(t)
	if st := status(w.admin, http.MethodPatch, "/api/users/alice", map[string]bool{"admin": true}); st != http.StatusOK {
		t.Fatal("promote")
	}
	if st := status(w.alice, http.MethodGet, "/api/users", nil); st != http.StatusOK {
		t.Fatal("promoted alice")
	}
	if st := status(w.admin, http.MethodPatch, "/api/users/alice", map[string]bool{"admin": false}); st != http.StatusOK {
		t.Fatal("demote")
	}
	if st := status(w.alice, http.MethodGet, "/api/users", nil); st != http.StatusForbidden {
		t.Fatal("a demoted admin's session kept admin rights")
	}
}
