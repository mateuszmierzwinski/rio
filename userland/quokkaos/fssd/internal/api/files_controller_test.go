package api

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func filesFixture(t *testing.T) (*harness, string, string) {
	h := newHarness(t)
	a := h.admin()
	b := h.user(a, "bob")
	h.share(a, map[string]string{"admin": "write", "bob": "read"})
	return h, a, b
}

func TestBrowseAndDownloadWithRange(t *testing.T) {
	h, a, _ := filesFixture(t)
	if s := decode[fileSharesResponse](t, h.call(http.MethodGet, "/api/files", a, nil)); len(s.Shares) != 1 || s.Shares[0].Perm != "write" {
		t.Fatalf("%+v", s)
	}
	l := decode[listingResponse](t, h.call(http.MethodGet, "/api/files/media?path=", a, nil))
	if len(l.Entries) != 2 || l.Perm != "write" {
		t.Fatalf("%+v", l)
	}
	req := httptest.NewRequest(http.MethodGet, "/files/media/a.txt", nil)
	req.AddCookie(&http.Cookie{Name: sessionCookie, Value: a})
	req.Header.Set("Range", "bytes=6-")
	rec := h.raw(req)
	expect(t, rec, http.StatusPartialContent)
	if rec.Body.String() != "world" || !strings.HasPrefix(rec.Header().Get("Content-Disposition"), "inline") {
		t.Fatalf("%q %v", rec.Body, rec.Header())
	}
	expect(t, h.call(http.MethodGet, "/files/media/nope.txt", a, nil), http.StatusNotFound)
	expect(t, h.call(http.MethodGet, "/api/files/media?path=../..", a, nil), http.StatusBadRequest)
	expect(t, h.call(http.MethodHead, "/files/media/a.txt", a, nil), http.StatusOK)
}

func TestHTMLIsServedAsAttachment(t *testing.T) {
	h, a, _ := filesFixture(t)
	_ = os.WriteFile(filepath.Join(h.root, "media", "x.html"), []byte("<script>alert(1)</script>"), 0o600)
	rec := h.call(http.MethodGet, "/files/media/x.html", a, nil)
	expect(t, rec, http.StatusOK)
	hd := rec.Header()
	if hd.Get("Content-Type") != octetStream || !strings.HasPrefix(hd.Get("Content-Disposition"), "attachment") ||
		!strings.Contains(hd.Get("Content-Security-Policy"), "sandbox") || hd.Get("X-Content-Type-Options") != "nosniff" {
		t.Fatalf("%v", hd)
	}
	if rec := h.call(http.MethodGet, "/files/media/a.txt?download=1", a, nil); !strings.HasPrefix(rec.Header().Get("Content-Disposition"), "attachment") {
		t.Fatal("download=1 ignored")
	}
}

func TestFileWritesNeedWrite(t *testing.T) {
	h, a, b := filesFixture(t)
	expect(t, h.call(http.MethodPost, "/api/files/media/mkdir", b, pathRequest{Path: "d"}), http.StatusForbidden)
	expect(t, h.call(http.MethodPost, "/api/files/media/mkdir", a, pathRequest{Path: "d"}), http.StatusOK)
	expect(t, h.call(http.MethodPost, "/api/files/media/mkdir", a, pathRequest{Path: "d"}), http.StatusConflict)
	expect(t, h.call(http.MethodPost, "/api/files/media/rename", b, renameRequest{From: "d", To: "e"}), http.StatusForbidden)
	expect(t, h.call(http.MethodPost, "/api/files/media/rename", a, renameRequest{From: "d", To: "e"}), http.StatusOK)
	expect(t, h.call(http.MethodPost, "/api/files/media/delete", b, pathRequest{Path: "e"}), http.StatusForbidden)
	expect(t, h.call(http.MethodPost, "/api/files/media/delete", a, pathRequest{Path: "e"}), http.StatusOK)
	for _, p := range []string{"/api/files/media/mkdir", "/api/files/media/rename", "/api/files/media/delete"} {
		expect(t, h.call(http.MethodPost, p, a, 1), http.StatusBadRequest)
	}
}

func TestStreamedPut(t *testing.T) {
	h, a, b := filesFixture(t)
	req := httptest.NewRequest(http.MethodPut, "/files/media/new.txt", strings.NewReader("streamed"))
	req.Header.Set("X-FSSD", "1")
	req.TransferEncoding = []string{"chunked"}
	req.AddCookie(&http.Cookie{Name: sessionCookie, Value: a})
	expect(t, h.raw(req), http.StatusCreated)
	got, _ := os.ReadFile(filepath.Join(h.root, "media", "new.txt"))
	if string(got) != "streamed" {
		t.Fatal(string(got))
	}
	expect(t, h.call(http.MethodPut, "/files/media/new2.txt", b, "x"), http.StatusForbidden)
}

func TestUnknownShareAndNoSession(t *testing.T) {
	h, a, _ := filesFixture(t)
	expect(t, h.call(http.MethodGet, "/api/files/other", a, nil), http.StatusNotFound)
	expect(t, h.call(http.MethodGet, "/files/media/a.txt", "", nil), http.StatusUnauthorized)
}
