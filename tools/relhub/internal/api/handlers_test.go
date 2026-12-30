// SPDX-License-Identifier: MIT

package api

import (
	"encoding/json"
	"errors"
	"net/http"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

func TestReleasePageListsPrograms(t *testing.T) {
	page := newRig(t, "", Config{}).get("/")
	body := page.Body.String()
	if page.Code != http.StatusOK || !strings.HasPrefix(page.Header().Get("Content-Type"), "text/html") {
		t.Fatalf("got %d %s", page.Code, page.Header().Get("Content-Type"))
	}
	for _, want := range []string{`<a href="/p/editor">editor</a>`, "1.1.5", "18 B", "2026-12-23"} {
		if !strings.Contains(body, want) {
			t.Errorf("the page lacks %q", want)
		}
	}
	if strings.Contains(body, "<script") {
		t.Error("the page carries a script")
	}
}

func TestReleasePageEscapesDescriptions(t *testing.T) {
	for _, path := range []string{"/", "/p/editor"} {
		body := newRig(t, "", Config{}).get(path).Body.String()
		if strings.Contains(body, "<script>alert(1)</script>") || !strings.Contains(body, "&lt;script&gt;alert(1)&lt;/script&gt;") {
			t.Errorf("%s: the description was not escaped", path)
		}
	}
}

func TestEmptyReleasePage(t *testing.T) {
	r := newRig(t, "", Config{})
	r.service.index = proto.Index{}
	if body := r.get("/").Body.String(); !strings.Contains(body, "Nothing has been published yet") {
		t.Fatal("an empty hub does not say so")
	}
}

func TestProgramPage(t *testing.T) {
	r := newRig(t, "", Config{})
	body := r.get("/p/editor").Body.String()
	for _, want := range []string{`href="/dl/editor/1.1.5/riscv64"`, strings.Repeat("ab", 32), "0123456789abcdef", "rio-get install editor"} {
		if !strings.Contains(body, want) {
			t.Errorf("the page lacks %q", want)
		}
	}
	if code := r.get("/p/shell").Code; code != http.StatusNotFound {
		t.Errorf("unknown program: %d", code)
	}
}

func TestIndexDocument(t *testing.T) {
	answer := newRig(t, "", Config{}).get(proto.PathIndex)
	var index proto.Index
	if err := json.Unmarshal(answer.Body.Bytes(), &index); err != nil {
		t.Fatal(err)
	}
	release := index.Programs[0].Releases[0]
	if release.Name != "editor" || release.Signature != "c2ln" || release.KeyID == "" || release.Size != 18 {
		t.Fatalf("release: %+v", release)
	}
	for _, key := range []string{`"versions"`, `"sha256"`, `"key_id"`, `"target"`} {
		if !strings.Contains(answer.Body.String(), key) {
			t.Errorf("the index lacks %s", key)
		}
	}
}

func TestDownload(t *testing.T) {
	r := newRig(t, "", Config{})
	answer := r.get("/dl/editor/1.1.5/riscv64")
	if answer.Code != http.StatusOK || answer.Body.String() != "the editor's bytes" {
		t.Fatalf("got %d %q", answer.Code, answer.Body.String())
	}
	header := answer.Header()
	if header.Get("Content-Length") != "18" || header.Get(proto.HeaderDigest) != strings.Repeat("ab", 32) ||
		header.Get("Content-Type") != "application/octet-stream" {
		t.Fatalf("headers: %v", header)
	}
}

func TestDownloadOfWhatIsNotThere(t *testing.T) {
	r := newRig(t, "", Config{})
	for _, path := range []string{"/dl/shell/1.1.5/riscv64", "/dl/%2e%2e/1.1.5/riscv64", "/dl/editor%00/1.1.5/riscv64"} {
		if code := r.get(path).Code; code != http.StatusNotFound {
			t.Errorf("%s: %d", path, code)
		}
	}
}

func TestHealthSaysOnlyOk(t *testing.T) {
	answer := newRig(t, "", Config{}).get(proto.PathHealth)
	if answer.Code != http.StatusOK || answer.Body.String() != "ok\n" {
		t.Fatalf("got %d %q", answer.Code, answer.Body.String())
	}
	if answer.Header().Get("Server") != "" || answer.Header().Get("X-Powered-By") != "" {
		t.Fatal("the hub names its software")
	}
}

func TestStylesheet(t *testing.T) {
	answer := newRig(t, "", Config{}).get("/style.css")
	if !strings.HasPrefix(answer.Header().Get("Content-Type"), "text/css") || !strings.Contains(answer.Body.String(), "body") {
		t.Fatalf("got %s", answer.Header().Get("Content-Type"))
	}
}

func TestTheHubsOwnTroubleIsLoggedNotTold(t *testing.T) {
	r := newRig(t, "", Config{})
	r.service.err = errors.New("open /var/lib/rio/relhub/releases: input/output error")
	for _, path := range []string{"/", proto.PathIndex} {
		answer := r.get(path)
		if answer.Code != http.StatusInternalServerError || strings.Contains(answer.Body.String(), "/var/lib") {
			t.Errorf("%s: %d %q", path, answer.Code, answer.Body.String())
		}
	}
	if !strings.Contains(r.log.text(), "input/output error") {
		t.Fatal("the failure was not logged")
	}
}
