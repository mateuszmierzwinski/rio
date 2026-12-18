package webdav

// Rule 25 regression suite for the WebDAV server, written from an
// attacker's side. Product class: WebDAV file server. Classes covered and
// the vendors they were first disclosed against:
//
//   - path traversal by encoding (%2e%2e, %2f, double encoding, backslash,
//     overlong UTF-8): Apache mod_dav / httpd CVE-2021-41773/42013, IIS
//     Unicode traversal CVE-2000-0884, nginx dav;
//   - Destination outside the share / to another host (MOVE/COPY escape):
//     Sabre/Nextcloud/ownCloud, nginx dav_methods COPY/MOVE;
//   - XXE and entity expansion in PROPFIND/PROPPATCH/LOCK bodies:
//     SabreDAV CVE-2013-1939, ownCloud/Nextcloud XXE advisories;
//   - Depth: infinity PROPFIND resource exhaustion: Apache
//     DavDepthInfinity, Sabre;
//   - overlong If header: IIS 6.0 ScStoragePathFromUrl CVE-2017-7269;
//   - lock exhaustion and lock-token misuse: mod_dav lock DB issues;
//   - authentication bypass (missing/malformed Basic, scheme case);
//   - cross-tenant access to shares not granted (IDOR);
//   - MOVE/COPY onto itself or into its own subtree (infinite recursion);
//   - stored XSS through served files: Nextcloud/ownCloud, mod_dav;
//   - symlink escape: Apache FollowSymLinks class, Nextcloud local storage;
//   - information leakage of host paths in error bodies;
//   - connection floods and slow headers (Slowloris class).

import (
	"encoding/base64"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

const secret = "TOPSECRET-host-file"

// plantSecret writes a file beside (outside) the docs share, where a
// traversal would find it.
func plantSecret(t *testing.T, d *davTest) {
	t.Helper()
	if err := os.WriteFile(filepath.Join(filepath.Dir(d.dirs["docs"]), "secret.txt"), []byte(secret), 0o644); err != nil {
		t.Fatal(err)
	}
}

// rawReq is a full HTTP/1.1 request as alice with a literal request target.
func rawReq(method, target string, headers ...string) string {
	var b strings.Builder
	b.WriteString(method + " " + target + " HTTP/1.1\r\nHost: h\r\nAuthorization: " + basicAlice + "\r\n")
	for _, h := range headers {
		b.WriteString(h + "\r\n")
	}
	b.WriteString("Content-Length: 0\r\nConnection: close\r\n\r\n")
	return b.String()
}

func TestCVETraversalByEncoding(t *testing.T) {
	d := newDAV(t, Config{})
	plantSecret(t, d)
	d.file("docs", "ok.txt", "fine")
	targets := []string{
		"/docs/../secret.txt", "/docs/%2e%2e/secret.txt", "/docs/%2E%2E%2Fsecret.txt", "/docs/..%2fsecret.txt",
		"/docs/%252e%252e/secret.txt", "/docs/..%5csecret.txt", "/docs/%5c..%5csecret.txt", "/docs/..\\secret.txt",
		"/docs/%c0%ae%c0%ae/secret.txt", "/docs/%c0%af../secret.txt", "/%2e%2e/secret.txt", "/docs/ok.txt%00/../../secret.txt",
		"/docs/./../secret.txt", "/docs/a/../../secret.txt", "/docs/.fssd/../../secret.txt",
	}
	for _, target := range targets {
		for _, m := range []string{http.MethodGet, "PROPFIND", "COPY"} {
			code, body := d.raw(rawReq(m, target, "Depth: 0", "Destination: /other/stolen.txt"))
			if code < 400 || strings.Contains(body, secret) {
				t.Errorf("%s %s = %d, body %.60q", m, target, code, body)
			}
		}
	}
	if _, ok := d.read("other", "stolen.txt"); ok {
		t.Fatal("traversal COPY wrote a file")
	}
}

func TestCVEReservedAreaHidden(t *testing.T) {
	d := newDAV(t, Config{})
	d.want(d.do(http.MethodPut, "/docs/x.txt", "x"), http.StatusCreated, "PUT")
	r := d.do("PROPFIND", "/docs/", "", "Depth: 1")
	if strings.Contains(strings.ToLower(r.body), ".fssd") {
		t.Fatal("reserved area listed")
	}
	for _, p := range []string{"/docs/.fssd/", "/docs/.FSSD/tmp", "/docs/%2efssd/stage"} {
		if r := d.do("PROPFIND", p, "", "Depth: 1"); r.code < 400 {
			t.Errorf("PROPFIND %s = %d", p, r.code)
		}
		if r := d.do(http.MethodPut, p+"/evil", "x"); r.code < 400 {
			t.Errorf("PUT under %s = %d", p, r.code)
		}
	}
}

func TestCVEDestinationEscape(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "A")
	cases := map[string]int{
		"http://evil.example/docs/x.txt":           http.StatusBadGateway,
		"http://" + d.host + "/private/x.txt":      http.StatusNotFound,
		"/private/x.txt":                           http.StatusNotFound,
		"/docs/../private/x.txt":                   http.StatusBadRequest,
		"/docs/%2e%2e/%2e%2e/x.txt":                http.StatusBadRequest,
		"/docs/..%5c..%5cx.txt":                    http.StatusBadRequest,
		"/":                                        http.StatusForbidden,
		"/docs/":                                   http.StatusForbidden,
		"/docs/.fssd/stage/x":                      http.StatusBadRequest,
		"file:///etc/passwd":                       http.StatusBadRequest,
		"docs/relative.txt":                        http.StatusBadRequest,
		"http://" + d.host + "/media/x.txt":        http.StatusForbidden,
		"//evil.example/docs/x.txt":                http.StatusBadGateway,
		"http://" + d.host + "@evil.example/x.txt": http.StatusBadGateway,
	}
	for dest, want := range cases {
		for _, m := range []string{"COPY", "MOVE"} {
			if r := d.do(m, "/docs/a.txt", "", "Destination: "+dest); r.code != want {
				t.Errorf("%s to %q = %d; want %d", m, dest, r.code, want)
			}
		}
	}
	if s, ok := d.read("docs", "a.txt"); !ok || s != "A" {
		t.Fatal("source damaged")
	}
	if entries, _ := os.ReadDir(d.dirs["private"]); len(entries) != 0 {
		t.Fatal("something reached bob's private share")
	}
}

// xmlAttacks are request bodies an XML parser must neither expand nor
// fetch: external entities, parameter entities, the billion laughs.
var xmlAttacks = map[string]string{
	"xxe file": `<?xml version="1.0"?><!DOCTYPE p [<!ENTITY x SYSTEM "file:///etc/passwd">]>
<D:propfind xmlns:D="DAV:"><D:prop><D:displayname>&x;</D:displayname></D:prop></D:propfind>`,
	"xxe parameter": `<?xml version="1.0"?><!DOCTYPE p [<!ENTITY % x SYSTEM "http://127.0.0.1:1/x.dtd">%x;]><D:propfind xmlns:D="DAV:"/>`,
	"billion laughs": `<?xml version="1.0"?><!DOCTYPE lolz [<!ENTITY lol "lol"><!ENTITY lol2 "&lol;&lol;&lol;&lol;&lol;&lol;&lol;&lol;&lol;&lol;">
<!ENTITY lol3 "&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;&lol2;"><!ENTITY lol4 "&lol3;&lol3;&lol3;&lol3;&lol3;&lol3;&lol3;&lol3;&lol3;&lol3;">]>
<D:lockinfo xmlns:D="DAV:"><D:owner>&lol4;</D:owner></D:lockinfo>`,
	"undeclared entity": `<D:propertyupdate xmlns:D="DAV:"><D:set><D:prop><x>&lol9;</x></D:prop></D:set></D:propertyupdate>`,
	"deep nesting":      strings.Repeat("<a>", 100000) + strings.Repeat("</a>", 100000),
	"wide":              `<D:propfind xmlns:D="DAV:"><D:prop>` + strings.Repeat("<D:getetag/>", 50000) + `</D:prop></D:propfind>`,
}

func TestCVEXMLBodies(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "A")
	for name, body := range xmlAttacks {
		for _, m := range []string{"PROPFIND", "PROPPATCH", "LOCK"} {
			start := time.Now()
			r := d.do(m, "/docs/a.txt", body, "Depth: 0")
			if r.code != http.StatusBadRequest && r.code != http.StatusRequestEntityTooLarge {
				t.Errorf("%s %s = %d", m, name, r.code)
			}
			if strings.Contains(r.body, "root:") || strings.Contains(r.body, "lollol") || time.Since(start) > 3*time.Second {
				t.Errorf("%s %s expanded or was slow", m, name)
			}
		}
	}
	big := `<D:propfind xmlns:D="DAV:"><!--` + strings.Repeat("x", 2<<20) + `--></D:propfind>`
	d.want(d.do("PROPFIND", "/docs/a.txt", big, "Depth: 0"), http.StatusRequestEntityTooLarge, "2 MiB body")
}

func TestCVEDepthAndSizeExhaustion(t *testing.T) {
	d := newDAV(t, Config{MaxPropfindEntries: 20, MaxCopyEntries: 15})
	for i := range 30 {
		d.file("docs", "many/f"+string(rune('a'+i%26))+string(rune('a'+i/26)), "x")
	}
	d.want(d.do("PROPFIND", "/docs/", "", "Depth: infinity"), http.StatusForbidden, "depth infinity")
	d.want(d.do("PROPFIND", "/docs/many/", "", "Depth: 1"), http.StatusInsufficientStorage, "listing over the entry cap")
	d.want(d.do(http.MethodGet, "/docs/many/", ""), http.StatusInsufficientStorage, "HTML listing over the entry cap")
	d.want(d.do("COPY", "/docs/many/", "", "Destination: /docs/copy/"), http.StatusInsufficientStorage, "COPY over the entry cap")
	if _, err := os.Stat(filepath.Join(d.dirs["docs"], "copy")); err == nil {
		t.Fatal("refused COPY left a partial tree")
	}
}

func TestCVEOverlongIfHeader(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "A")
	long := "If: <http://localhost/" + strings.Repeat("潭", 3000) + "> (Not <locktoken:write1>) <http://localhost/bbbbbbb" + strings.Repeat("瑲", 2000) + "> (Not <locktoken:write2>)"
	for _, m := range []string{"PROPFIND", http.MethodPut, "LOCK", "PROPPATCH", http.MethodDelete} {
		if r := d.do(m, "/docs/a.txt", "", long); r.code != http.StatusBadRequest {
			t.Errorf("%s with a long If = %d", m, r.code)
		}
	}
	code, _ := d.raw(rawReq("PROPFIND", "/docs/", "If: ("+strings.Repeat("<urn:x>", 20000)+")"))
	if code != http.StatusRequestHeaderFieldsTooLarge && code != 0 {
		t.Fatalf("header over MaxHeaderBytes = %d", code)
	}
	d.want(d.do("PROPFIND", "/docs/a.txt", "", "Depth: 0"), http.StatusMultiStatus, "server alive afterwards")
	if s, _ := d.read("docs", "a.txt"); s != "A" {
		t.Fatal("file changed")
	}
}

func TestCVELockExhaustionAndTimeouts(t *testing.T) {
	d := newDAV(t, Config{MaxLocksPerUser: 3, MaxLockTimeout: time.Minute})
	for i := range 3 {
		r, _ := d.lock("alice", "/docs/l"+string(rune('a'+i)), lockBody, "Timeout: Second-4100000000")
		d.want(r, http.StatusCreated, "lock within the cap")
		if !strings.Contains(r.body, "Second-60") {
			t.Fatalf("timeout not capped: %s", r.body)
		}
	}
	r, _ := d.lock("alice", "/docs/ld", lockBody)
	d.want(r, http.StatusServiceUnavailable, "lock past the per-user cap")
	r, _ = d.lock("bob", "/docs/le", lockBody)
	d.want(r, http.StatusCreated, "another user still locks")
	if _, ok := d.read("docs", "ld"); ok {
		t.Fatal("refused lock created a file")
	}
}

func TestCVEAuthBypass(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "a.txt", "A")
	b64 := func(s string) string { return base64.StdEncoding.EncodeToString([]byte(s)) }
	headers := []string{
		"", "Basic", "Basic ", "Basic !!!notbase64", "Basic " + b64("alice"), "Basic " + b64(":pw-alice"),
		"Basic " + b64("alice:"), "Basic " + b64("alice:wrong"), "Bearer " + b64("alice:pw-alice"),
		"Digest username=\"alice\"", "basic " + b64("alice:wrong"), "Basic " + b64("alice:pw-alice\x00"),
		"Basic " + b64("ALICE:pw-alice"), "Basic " + b64("alice:pw-alice ") + "x",
	}
	for _, h := range headers {
		for _, m := range []string{http.MethodGet, http.MethodPut, http.MethodDelete, "PROPFIND", "MKCOL", "LOCK", "MOVE", "COPY", "PROPPATCH", http.MethodOptions} {
			req, _ := http.NewRequest(m, d.base+"/docs/a.txt", strings.NewReader("pwned"))
			req.Header.Set("Destination", "/docs/b.txt")
			if h != "" {
				req.Header.Set("Authorization", h)
			}
			if r := d.send(req); r.code != http.StatusUnauthorized {
				t.Errorf("%s with Authorization %q = %d", m, h, r.code)
			}
		}
	}
	if s, ok := d.read("docs", "a.txt"); !ok || s != "A" {
		t.Fatal("unauthenticated request changed the share")
	}
	req, _ := http.NewRequest("PROPFIND", d.base+"/docs/", nil)
	req.Header.Set("Authorization", "basic "+b64("alice:pw-alice"))
	d.want(d.send(req), http.StatusMultiStatus, "lowercase scheme with valid credentials (RFC 7617)")
}

func TestCVECrossTenant(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("private", "bob.txt", "bob's")
	r, btok := d.lock("bob", "/private/bob.txt", lockBody)
	d.want(r, http.StatusOK, "bob locks his file")
	for _, m := range []string{http.MethodGet, "PROPFIND", http.MethodPut, http.MethodDelete, "MKCOL", "LOCK", "PROPPATCH", "UNLOCK", http.MethodOptions} {
		if r := d.do(m, "/private/bob.txt", "", "Lock-Token: <"+btok+">", "Depth: 0"); r.code != http.StatusNotFound {
			t.Errorf("alice %s on bob's share = %d", m, r.code)
		}
	}
	d.want(d.do("COPY", "/private/bob.txt", "", "Destination: /docs/stolen.txt"), http.StatusNotFound, "COPY out of bob's share")
	if strings.Contains(d.do("PROPFIND", "/", "", "Depth: 1").body, "private") {
		t.Fatal("bob's share listed to alice")
	}
	if strings.Contains(d.do(http.MethodGet, "/", "").body, "private") {
		t.Fatal("bob's share in alice's HTML listing")
	}
	d.file("docs", "shared.txt", "s")
	_, tok := d.lock("bob", "/docs/shared.txt", lockBody)
	d.want(d.do(http.MethodPut, "/docs/shared.txt", "x", "If: (<"+tok+">)"), http.StatusLocked, "alice reusing bob's token")
	d.want(d.do(http.MethodPut, "/docs/shared.txt", "x", "If: <"+d.base+"/private/bob.txt> (<"+btok+">)"), http.StatusPreconditionFailed, "If tag on bob's share")
	if s, _ := d.read("private", "bob.txt"); s != "bob's" {
		t.Fatal("bob's file changed")
	}
}

func TestCVECopyMoveOntoItself(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "d/sub/f.txt", "F")
	cases := map[string]string{
		"COPY /docs/d":     "/docs/d/sub/copy",
		"COPY /docs/d/":    "/docs/d",
		"MOVE /docs/d":     "/docs/d/sub/moved",
		"MOVE /docs/d/sub": "/docs/d",
		"MOVE /docs/d/":    "/docs/d/",
	}
	for req, dest := range cases {
		m, p, _ := strings.Cut(req, " ")
		if r := d.do(m, p, "", "Destination: "+dest); r.code != http.StatusForbidden {
			t.Errorf("%s -> %s = %d", req, dest, r.code)
		}
	}
	if s, ok := d.read("docs", "d/sub/f.txt"); !ok || s != "F" {
		t.Fatal("tree damaged")
	}
}

func TestCVEStoredXSS(t *testing.T) {
	d := newDAV(t, Config{})
	payload := `<html><script>alert(document.cookie)</script></html>`
	for _, name := range []string{"x.html", "x.HTM", "x.svg", "x.xml", "x.xhtml"} {
		d.want(d.do(http.MethodPut, "/docs/"+name, payload), http.StatusCreated, "PUT "+name)
		r := d.do(http.MethodGet, "/docs/"+name, "")
		if !strings.HasPrefix(r.hdr.Get("Content-Disposition"), "attachment") || r.hdr.Get("X-Content-Type-Options") != "nosniff" ||
			!strings.Contains(r.hdr.Get("Content-Security-Policy"), "sandbox") {
			t.Errorf("GET %s headers %v", name, r.hdr)
		}
	}
	d.want(d.do(http.MethodPut, "/docs/x.txt", payload), http.StatusCreated, "PUT txt")
	r := d.do(http.MethodGet, "/docs/x.txt", "")
	if !strings.HasPrefix(r.hdr.Get("Content-Type"), "text/plain") || r.hdr.Get("X-Content-Type-Options") != "nosniff" {
		t.Fatalf("txt headers %v", r.hdr)
	}
	if ct := d.do(http.MethodGet, "/docs/x.txt", "", "Range: bytes=0-5").hdr.Get("Content-Type"); !strings.HasPrefix(ct, "text/plain") {
		t.Fatalf("ranged GET type %q", ct)
	}
	d.want(d.do(http.MethodPut, "/docs/noext", payload), http.StatusCreated, "PUT noext")
	if ct := d.do(http.MethodGet, "/docs/noext", "").hdr.Get("Content-Type"); ct != "application/octet-stream" {
		t.Fatalf("sniffed type %q", ct)
	}
	owner := `<D:lockinfo xmlns:D="DAV:"><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype>
<D:owner><x:script xmlns:x="http://www.w3.org/1999/xhtml">alert(1)</x:script>&lt;img src=x onerror=alert(1)&gt;</D:owner></D:lockinfo>`
	lr, _ := d.lock("alice", "/docs/x.txt", owner)
	if strings.Contains(lr.body, "<x:script") || strings.Contains(lr.body, "<img") {
		t.Fatalf("lock owner markup echoed: %s", lr.body)
	}
}

func TestCVESymlinkEscape(t *testing.T) {
	d := newDAV(t, Config{})
	plantSecret(t, d)
	outside := filepath.Dir(d.dirs["docs"])
	if err := os.Symlink(filepath.Join(outside, "secret.txt"), filepath.Join(d.dirs["docs"], "link.txt")); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(d.dirs["docs"], "linkdir")); err != nil {
		t.Fatal(err)
	}
	for _, c := range []methodCase{
		{http.MethodGet, "/docs/link.txt", ""}, {http.MethodGet, "/docs/linkdir/secret.txt", ""},
		{"PROPFIND", "/docs/linkdir/", "Depth: 1"}, {"COPY", "/docs/link.txt", "Destination: /docs/copied.txt"},
		{"COPY", "/docs/linkdir/secret.txt", "Destination: /other/s.txt"}, {http.MethodPut, "/docs/linkdir/planted.txt", ""},
		{"MKCOL", "/docs/linkdir/newdir", ""}, {http.MethodDelete, "/docs/linkdir/secret.txt", ""},
		{"MOVE", "/docs/linkdir/secret.txt", "Destination: /docs/s.txt"},
	} {
		r := d.do(c.m, c.p, "", c.h)
		if r.code < 400 || strings.Contains(r.body, secret) {
			t.Errorf("%s %s through a symlink = %d", c.m, c.p, r.code)
		}
	}
	if b, err := os.ReadFile(filepath.Join(outside, "secret.txt")); err != nil || string(b) != secret {
		t.Fatal("secret changed or removed through a symlink")
	}
	if _, err := os.Stat(filepath.Join(outside, "planted.txt")); err == nil {
		t.Fatal("file planted outside the share")
	}
	if strings.Contains(d.do("PROPFIND", "/docs/", "", "Depth: 1").body, "link") {
		t.Fatal("symlinks listed")
	}
}

func TestCVENoHostPathsInErrors(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "f.txt", "x")
	reqs := []methodCase{
		{http.MethodGet, "/docs/missing", ""}, {http.MethodPut, "/docs/no/parent", ""}, {"MKCOL", "/docs/f.txt", ""},
		{"PROPFIND", "/docs/%5c", ""}, {http.MethodDelete, "/docs/missing", ""}, {"MOVE", "/docs/f.txt", "Destination: /docs/no/x"},
		{"LOCK", "/docs/no/x", ""}, {"PROPPATCH", "/docs/f.txt", ""},
	}
	for _, c := range reqs {
		r := d.do(c.m, c.p, "", c.h)
		if strings.Contains(r.body, os.TempDir()) || strings.Contains(r.body, "no such file") || strings.Contains(r.body, "syscall") {
			t.Errorf("%s %s leaked: %q", c.m, c.p, r.body)
		}
	}
}

func TestCVEConnectionFloodAndSlowHeaders(t *testing.T) {
	d := newDAV(t, Config{MaxConnsPerIP: 2, ReadHeaderTimeout: 300 * time.Millisecond})
	var held []net.Conn
	for range 2 {
		c, err := net.Dial("tcp", d.host)
		if err != nil {
			t.Fatal(err)
		}
		held = append(held, c)
		_, _ = c.Write([]byte("PROPFIND / HTTP/1.1\r\nHost: h\r\n")) // never finished
	}
	extra, err := net.Dial("tcp", d.host)
	if err != nil {
		t.Fatal(err)
	}
	_ = extra.SetReadDeadline(time.Now().Add(2 * time.Second))
	if n, _ := extra.Read(make([]byte, 1)); n != 0 {
		t.Fatal("third connection from one address was served")
	}
	_ = extra.Close()
	for _, c := range held {
		_ = c.SetReadDeadline(time.Now().Add(3 * time.Second))
		buf := make([]byte, 512)
		n, _ := c.Read(buf)
		if n > 0 && !strings.Contains(string(buf[:n]), "408") {
			t.Fatalf("slow header answered %q", buf[:n])
		}
		_ = c.Close()
	}
	time.Sleep(100 * time.Millisecond)
	d.want(d.do("PROPFIND", "/", "", "Depth: 0"), http.StatusMultiStatus, "slots released")
}

func TestCVEMethodOverrideIgnored(t *testing.T) {
	d := newDAV(t, Config{})
	d.file("docs", "keep.txt", "k")
	d.do(http.MethodGet, "/docs/keep.txt", "", "X-HTTP-Method-Override: DELETE", "X-Method-Override: DELETE")
	if _, ok := d.read("docs", "keep.txt"); !ok {
		t.Fatal("method override honoured")
	}
}
