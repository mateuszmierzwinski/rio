// SPDX-License-Identifier: MIT

// Package cve is relhub's security regression suite (CLAUDE.md Rule 25).
//
// The product class is a **software update system**: a repository that
// distributes programs (the hub) and a client that installs them with root's
// rights (rio-get). The classes below are named by class, not by identifier:
// this machine reaches no CVE database from the test environment, and a
// wrong number is worse than none (Rule 25.2's audit is repeated when one is
// reachable). Where they come from:
//
//   - **Update-framework attacks** (the catalogue TUF was written against,
//     and the bugs found in APT, YUM, opkg, pip and Sparkle over the years):
//     arbitrary package, rollback/replay, wrong-software ("mix and match"),
//     endless data, slow retrieval, a compromised or lying mirror, a
//     signature that is checked on the wrong bytes or not at all, a
//     redirect followed to another host.
//   - **Repository/registry server classes** (Artifactory, Nexus, Gitea
//     packages, npm/PyPI-style registries): unauthenticated or wrongly
//     authenticated publish, overwrite of a published version, path
//     traversal on upload and on download (zip-slip's cousin: a name that
//     is a path), unbounded upload, slow-body exhaustion, stored XSS through
//     package metadata on the listing page, secrets in logs.
//   - **The standard web classes** that apply to a service with no accounts
//     and no database: injection through path values, method confusion,
//     directory listing, information disclosure in errors and headers.
//
// Not applicable, and why: SQL/command/template injection (no database, no
// exec, html/template with no user-controlled template), CSRF and session
// handling (no cookies, no browser-authenticated action: publishing needs a
// bearer token a browser never sends by itself), SSRF (the hub fetches
// nothing), prompt injection (no LLM).
package cve

import (
	"bytes"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/api"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/test/harness"
)

// published is how many releases the hub's index holds.
func published(t *testing.T, w *harness.World) int {
	t.Helper()
	_, text, _ := w.Get(proto.PathIndex)
	return strings.Count(text, `"signature"`)
}

// filesUnder is every file below dir, relative to it.
func filesUnder(t *testing.T, dir string) []string {
	t.Helper()
	var found []string
	err := filepath.WalkDir(dir, func(path string, entry os.DirEntry, err error) error {
		if err == nil && !entry.IsDir() {
			relative, _ := filepath.Rel(dir, path)
			found = append(found, relative)
		}
		return err
	})
	if err != nil {
		t.Fatal(err)
	}
	return found
}

// goodRelease is a correctly signed release and its bytes.
func goodRelease(w *harness.World, name, version string) (proto.Release, []byte) {
	body := []byte("the bytes of " + name + " " + version)
	return harness.Sign(w.Private, name, version, harness.Target, body), body
}

// Unauthenticated and wrongly authenticated publish.
func TestPublishWithoutOrWithAWrongToken(t *testing.T) {
	w := harness.New(t, harness.Options{})
	release, body := goodRelease(w, "editor", "1.1.5")
	tokens := []string{"", "guess", w.Token + "x", w.Token[:len(w.Token)-1], strings.ToUpper(w.Token), "null", "undefined"}
	for _, token := range tokens {
		if status, _ := w.PostForm(token, harness.FieldsOf(release), body); status != http.StatusUnauthorized {
			t.Errorf("token %q: status %d", token, status)
		}
	}
	for _, header := range []string{"Basic " + w.Token, w.Token, "bearer " + w.Token, "Bearer"} {
		request, _ := http.NewRequest(http.MethodPost, w.HubURL+proto.PathPublish, strings.NewReader("x"))
		request.Header.Set("Authorization", header)
		response, err := http.DefaultClient.Do(request)
		if err != nil {
			t.Fatal(err)
		}
		if err := response.Body.Close(); err != nil {
			t.Fatal(err)
		}
		if response.StatusCode != http.StatusUnauthorized {
			t.Errorf("Authorization %q: status %d", header, response.StatusCode)
		}
	}
	if status, _, _ := w.Get(proto.PathPublish + "?token=" + w.Token); status == http.StatusOK || status == http.StatusCreated {
		t.Errorf("a token in the URL was honoured: %d", status)
	}
	if published(t, w) != 0 {
		t.Fatal("something was published without the token")
	}
}

// The token alone is not enough: the hub stores only what a trusted
// publisher signed. A thief of the token cannot publish.
func TestPublishSignedByAnUntrustedKey(t *testing.T) {
	w := harness.New(t, harness.Options{})
	stranger := harness.New(t, harness.Options{}).Private
	body := []byte("a stranger's program")
	release := harness.Sign(stranger, "editor", "1.1.5", harness.Target, body)
	if status, _ := w.PostForm(w.Token, harness.FieldsOf(release), body); status != http.StatusForbidden {
		t.Errorf("a stranger's key: status %d", status)
	}
	borrowed := release
	borrowed.KeyID = harness.Sign(w.Private, "x", "1.1.5", harness.Target, nil).KeyID
	if status, _ := w.PostForm(w.Token, harness.FieldsOf(borrowed), body); status != http.StatusForbidden {
		t.Errorf("a stranger's signature under the trusted key's id: status %d", status)
	}
	if published(t, w) != 0 {
		t.Fatal("an untrusted release was stored")
	}
}

// What is uploaded must be what was signed: the hub counts and hashes the
// bytes itself.
func TestPublishOfBytesThatAreNotTheSignedOnes(t *testing.T) {
	w := harness.New(t, harness.Options{})
	release, body := goodRelease(w, "editor", "1.1.5")
	tampered := bytes.Replace(body, []byte("bytes"), []byte("bytez"), 1)
	cases := map[string][]byte{"tampered": tampered, "truncated": body[:len(body)-1], "extended": append(bytes.Clone(body), "!"...), "empty": nil}
	for name, sent := range cases {
		if status, _ := w.PostForm(w.Token, harness.FieldsOf(release), sent); status != http.StatusUnprocessableEntity {
			t.Errorf("%s: status %d", name, status)
		}
	}
	changed := release
	changed.Description = "a description is not signed, but the manifest is"
	changed.Version = "1.1.6"
	if status, _ := w.PostForm(w.Token, harness.FieldsOf(changed), body); status != http.StatusForbidden {
		t.Errorf("a manifest field changed after signing: status %d", status)
	}
	if published(t, w) != 0 || len(filesUnder(t, filepath.Join(w.HubData, "staging"))) != 0 {
		t.Fatal("a mismatching upload was stored or left in staging")
	}
}

// Releases are immutable: nobody, with any right, replaces a version.
func TestRepublishingAnExistingVersion(t *testing.T) {
	w := harness.New(t, harness.Options{})
	release, body := goodRelease(w, "editor", "1.1.5")
	if status, answer := w.PostForm(w.Token, harness.FieldsOf(release), body); status != http.StatusCreated {
		t.Fatalf("first publish: %d %s", status, answer)
	}
	other := []byte("a replacement with a valid signature")
	replacement := harness.Sign(w.Private, "editor", "1.1.5", harness.Target, other)
	for name, attempt := range map[string]proto.Release{"same bytes": release, "new bytes": replacement} {
		sent := body
		if name == "new bytes" {
			sent = other
		}
		if status, _ := w.PostForm(w.Token, harness.FieldsOf(attempt), sent); status != http.StatusConflict {
			t.Errorf("%s: status %d", name, status)
		}
	}
	if _, served, _ := w.Get(proto.DownloadPath(release.Manifest)); served != string(body) {
		t.Fatal("a published release was replaced")
	}
}

// Names, versions and targets that are paths, on upload. Each is signed by
// the trusted key, so only the grammar stands between it and the disk.
func TestPathTraversalOnPublish(t *testing.T) {
	w := harness.New(t, harness.Options{})
	body := []byte("x")
	long := strings.Repeat("a", 65)
	hostile := [][3]string{
		{"../../escape", "1.1.5", harness.Target}, {"/etc/cron.d/x", "1.1.5", harness.Target}, {"..", "1.1.5", harness.Target},
		{"a/b", "1.1.5", harness.Target}, {"a\\b", "1.1.5", harness.Target}, {"a\x00b", "1.1.5", harness.Target},
		{".hidden", "1.1.5", harness.Target}, {long, "1.1.5", harness.Target}, {"Editor", "1.1.5", harness.Target}, {"", "1.1.5", harness.Target},
		{"editor", "../../../1.1.5", harness.Target}, {"editor", "1.1.5/..", harness.Target}, {"editor", "1.1", harness.Target},
		{"editor", "1.1.5\x00", harness.Target}, {"editor", "01.1.5", harness.Target}, {"editor", "1.1." + strings.Repeat("9", 40), harness.Target},
		{"editor", "1.1.5", "../riscv64"}, {"editor", "1.1.5", "/tmp/x"}, {"editor", "1.1.5", "risc\x00v"}, {"editor", "1.1.5", strings.Repeat("a", 33)},
	}
	before := filesUnder(t, filepath.Dir(w.HubData))
	for _, parts := range hostile {
		release := harness.Sign(w.Private, parts[0], parts[1], parts[2], body)
		if status, _ := w.PostForm(w.Token, harness.FieldsOf(release), body); status != http.StatusBadRequest {
			t.Errorf("%q: status %d", parts, status)
		}
	}
	if after := filesUnder(t, filepath.Dir(w.HubData)); len(after) != len(before) {
		t.Fatalf("a refused name left files behind: %v", after)
	}
}

// The same on download, as raw request targets so that no client library
// tidies the path first. Every answer is a refusal and none is a file.
func TestPathTraversalOnDownload(t *testing.T) {
	w := harness.New(t, harness.Options{})
	w.MustPublish("editor", "1.1.5", "An editor", []byte("the editor"))
	secret := filepath.Join(w.HubData, "secret.txt")
	if err := os.WriteFile(secret, []byte("TOP-SECRET-CONTENT"), 0o600); err != nil {
		t.Fatal(err)
	}
	targets := []string{
		"/dl/../secret.txt", "/dl/editor/1.1.5/../../../secret.txt", "/dl/%2e%2e/%2e%2e/secret.txt", "/dl/editor/1.1.5/riscv64/../../../../secret.txt",
		"/dl/..%2f..%2fsecret.txt/1.1.5/riscv64", "/dl/editor/..%2f..%2f..%2fsecret.txt/riscv64", "/dl/editor/1.1.5/%2e%2e%2fartifact",
		"/dl/editor%00/1.1.5/riscv64", "/dl//etc/passwd", "/dl/editor/1.1.5/riscv64/artifact", "/dl/editor/1.1.5/release.json",
		"//etc/passwd", "/p/..%2f..%2fsecret.txt", "/p/" + strings.Repeat("a", 5000), "/style.css/../../secret.txt", "/web/index.html",
		"/releases/editor/1.1.5/riscv64/artifact", "/staging/", "/dl/", "/dl/editor/", "/dl/editor/1.1.5/",
	}
	address := strings.TrimPrefix(w.HubURL, "http://")
	for _, target := range targets {
		status, answer := rawGet(t, address, target)
		if status == http.StatusOK || strings.Contains(answer, "TOP-SECRET-CONTENT") || strings.Contains(answer, "root:") {
			t.Errorf("%s: status %d, answer %q", target, status, answer)
		}
	}
}

// rawGet sends a request line exactly as given and returns the status and
// everything that came back.
func rawGet(t *testing.T, address, target string) (int, string) {
	t.Helper()
	conn, err := net.DialTimeout("tcp", address, 5*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = conn.Close() }()
	_ = conn.SetDeadline(time.Now().Add(10 * time.Second))
	if _, err := fmt.Fprintf(conn, "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", target, address); err != nil {
		t.Fatal(err)
	}
	answer, _ := io.ReadAll(conn)
	var status int
	_, _ = fmt.Sscanf(string(answer), "HTTP/1.1 %d", &status)
	return status, string(answer)
}

// An upload larger than the hub accepts: declared honestly, declared small
// and sent large, and simply enormous. The limit holds while reading.
func TestOversizedUpload(t *testing.T) {
	w := harness.New(t, harness.Options{MaxArtifact: 4096})
	large := bytes.Repeat([]byte("L"), 4097)
	honest := harness.Sign(w.Private, "editor", "1.1.5", harness.Target, large)
	if status, _ := w.PostForm(w.Token, harness.FieldsOf(honest), large); status != http.StatusRequestEntityTooLarge {
		t.Errorf("declared too large: status %d", status)
	}
	small := []byte("small")
	lying := harness.Sign(w.Private, "editor", "1.1.6", harness.Target, small)
	if status, _ := w.PostForm(w.Token, harness.FieldsOf(lying), bytes.Repeat([]byte("L"), 3<<20)); status != http.StatusUnprocessableEntity && status != http.StatusRequestEntityTooLarge {
		t.Errorf("declared small, sent 3 MiB: status %d", status)
	}
	padded := append(harness.FieldsOf(lying), harness.Field{Name: "padding", Value: strings.Repeat("p", 2<<20)})
	if status, _ := w.PostForm(w.Token, padded, small); status != http.StatusBadRequest && status != http.StatusRequestEntityTooLarge {
		t.Errorf("a 2 MiB text field: status %d", status)
	}
	exact := bytes.Repeat([]byte("E"), 4096)
	atLimit := harness.Sign(w.Private, "editor", "1.1.7", harness.Target, exact)
	if status, answer := w.PostForm(w.Token, harness.FieldsOf(atLimit), exact); status != http.StatusCreated {
		t.Errorf("exactly the limit: status %d %s", status, answer)
	}
	if published(t, w) != 1 || len(filesUnder(t, filepath.Join(w.HubData, "staging"))) != 0 {
		t.Fatal("an oversized upload was stored or left in staging")
	}
}

// Slow and never-ending requests: headers that never finish, and a body
// that starts and stops. The hub hangs up; nothing is stored.
func TestSlowAndNeverEndingRequests(t *testing.T) {
	limits := api.Limits{ReadHeader: 300 * time.Millisecond, Read: 600 * time.Millisecond, Write: 2 * time.Second, Idle: time.Second}
	w := harness.New(t, harness.Options{Limits: limits})
	address := strings.TrimPrefix(w.HubURL, "http://")
	openings := map[string]string{
		"silent":             "",
		"half a header":      "GET / HTTP/1.1\r\nHost: hub\r\nX-Slow: ",
		"body never arrives": "POST /api/publish HTTP/1.1\r\nHost: hub\r\nAuthorization: Bearer " + w.Token + "\r\nContent-Type: multipart/form-data; boundary=b\r\nContent-Length: 100000\r\n\r\n--b\r\nContent-Disposition: form-data; name=\"name\"\r\n\r\nedi",
	}
	for name, opening := range openings {
		if held := heldFor(t, address, opening); held > 5*time.Second {
			t.Errorf("%s: the hub held the connection for %v", name, held)
		}
	}
	if status, _, _ := w.Get(proto.PathHealth); status != http.StatusOK {
		t.Fatal("the hub stopped answering after slow callers")
	}
	if published(t, w) != 0 || len(filesUnder(t, filepath.Join(w.HubData, "staging"))) != 0 {
		t.Fatal("a half-sent upload was stored or left in staging")
	}
}

// heldFor sends the opening of a request, then nothing, and measures how
// long the hub keeps the connection.
func heldFor(t *testing.T, address, opening string) time.Duration {
	t.Helper()
	conn, err := net.DialTimeout("tcp", address, 5*time.Second)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = conn.Close() }()
	_, _ = io.WriteString(conn, opening)
	started := time.Now()
	_ = conn.SetReadDeadline(time.Now().Add(10 * time.Second))
	_, _ = io.ReadAll(conn)
	return time.Since(started)
}

// Stored XSS through release metadata: the description is the one free-text
// field, and it is shown on the release page.
func TestHTMLInjectionInDescriptions(t *testing.T) {
	w := harness.New(t, harness.Options{})
	payloads := []string{
		`<script>alert(document.domain)</script>`,
		`"><img src=x onerror=alert(1)>`,
		`</td></tr></table><iframe src="//evil.example"></iframe>`,
		`{{.Name}} {{template "head"}} <style>body{display:none}</style>`,
		`javascript:alert(1) ' onmouseover='alert(1)`,
	}
	pages := []string{"/"}
	for i, payload := range payloads {
		w.MustPublish(fmt.Sprintf("program-%d", i), "1.1.5", payload, []byte{byte(i)})
		pages = append(pages, fmt.Sprintf("/p/program-%d", i))
	}
	for _, path := range pages {
		noLiveMarkup(t, w, path)
	}
	if _, page, _ := w.Get("/"); !strings.Contains(page, "&lt;script&gt;alert(document.domain)&lt;/script&gt;") {
		t.Error("the description is not shown escaped")
	}
}

// noLiveMarkup asserts a page carries none of the payloads as markup, and a
// policy that would stop them if one did.
func noLiveMarkup(t *testing.T, w *harness.World, path string) {
	t.Helper()
	_, page, header := w.Get(path)
	for _, live := range []string{"<script", "<img", "<iframe", "<style>body", "onerror=alert(1)>", "' onmouseover='"} {
		if strings.Contains(page, live) {
			t.Errorf("%s: the page carries live markup %q", path, live)
		}
	}
	if !strings.Contains(header.Get("Content-Security-Policy"), "default-src 'none'") {
		t.Errorf("%s: no content security policy", path)
	}
}

// A description is one line: header and log injection through it is refused
// at the door.
func TestMultiLineDescriptionIsRefused(t *testing.T) {
	w := harness.New(t, harness.Options{})
	for _, description := range []string{"line one\r\n<script>alert(1)</script>", "tab\there", "esc\x1b[2J", strings.Repeat("d", 201)} {
		release := harness.Sign(w.Private, "sneaky", "1.1.5", harness.Target, []byte("x"))
		release.Description = description
		if status, _ := w.PostForm(w.Token, harness.FieldsOf(release), []byte("x")); status != http.StatusBadRequest {
			t.Errorf("%q: status %d", description, status)
		}
	}
}

// The hub tells nobody what it is running, and lists no directory.
func TestDisclosure(t *testing.T) {
	w := harness.New(t, harness.Options{})
	w.MustPublish("editor", "1.1.5", "An editor", []byte("the editor"))
	for _, path := range []string{"/", proto.PathHealth, proto.PathIndex, "/nowhere", "/dl/editor/1.1.5/riscv64"} {
		_, body, header := w.Get(path)
		if header.Get("Server") != "" || header.Get("X-Powered-By") != "" || header.Get("X-Relhub-Version") != "" {
			t.Errorf("%s: the hub names its software: %v", path, header)
		}
		if path != "/dl/editor/1.1.5/riscv64" && (strings.Contains(body, "go1.") || strings.Contains(body, w.HubData)) {
			t.Errorf("%s: the answer discloses the runtime or a path", path)
		}
	}
	if _, health, _ := w.Get(proto.PathHealth); health != "ok\n" {
		t.Errorf("healthz says more than ok: %q", health)
	}
}

// A method the hub does not serve changes nothing, token or no token.
func TestMethodsThatAreNotServed(t *testing.T) {
	w := harness.New(t, harness.Options{})
	w.MustPublish("editor", "1.1.5", "An editor", []byte("the editor"))
	target, _ := url.JoinPath(w.HubURL, "/dl/editor/1.1.5/riscv64")
	for _, method := range []string{http.MethodPut, http.MethodDelete, http.MethodPatch, http.MethodPost} {
		request, _ := http.NewRequest(method, target, strings.NewReader("replacement"))
		request.Header.Set("Authorization", "Bearer "+w.Token)
		response, err := http.DefaultClient.Do(request)
		if err != nil {
			t.Fatal(err)
		}
		if err := response.Body.Close(); err != nil {
			t.Fatal(err)
		}
		if response.StatusCode != http.StatusMethodNotAllowed {
			t.Errorf("%s of a release: status %d", method, response.StatusCode)
		}
	}
	if _, body, _ := w.Get("/dl/editor/1.1.5/riscv64"); body != "the editor" {
		t.Fatal("a release was changed by a method the hub does not serve")
	}
}
