package api

import (
	"errors"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

func testContext() (*gin.Context, *httptest.ResponseRecorder) {
	rec := httptest.NewRecorder()
	c, _ := gin.CreateTestContext(rec)
	return c, rec
}

func TestDecodeJSON(t *testing.T) {
	var v pathRequest
	if decodeJSON(strings.NewReader(`{"path":"a"}`), &v) != nil || v.Path != "a" {
		t.Fatal("ok")
	}
	for _, bad := range []string{`{"path":1}`, `{"x":1}`, `{"path":"a"} {}`, ``, `[`} {
		if !errors.Is(decodeJSON(strings.NewReader(bad), &v), ErrBadJSON) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestParseContentRange(t *testing.T) {
	r, err := parseContentRange("bytes 0-3/10")
	if err != nil || r != (contentRange{0, 3, 10}) {
		t.Fatal("ok")
	}
	for _, bad := range []string{"", "bytes 3-0/10", "bytes 0-10/10", "bytes -1-3/10", "bytes 0-3/*", "items 0-3/10", "bytes 0-3", "bytes +0-3/10", "bytes 0- 3/10", "bytes 0-99999999999999999999/1"} {
		if _, err := parseContentRange(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestMediaTypeAndDisposition(t *testing.T) {
	for name, inline := range map[string]bool{"a.MP4": true, "b.webm": true, "c.png": true, "d.txt": true,
		"e.svg": false, "f.html": false, "g": false, "h.js": false, "i.pdf": false} {
		_, got := mediaType(name)
		if got != inline {
			t.Errorf("%s inline=%v", name, got)
		}
	}
	d := contentDisposition("zażółć \"x\".txt", false)
	if !strings.HasPrefix(d, `attachment; filename="za________ _x_.txt"`) || !strings.Contains(d, "filename*=UTF-8''za%C5%BC") {
		t.Fatal(d)
	}
	if !strings.HasPrefix(contentDisposition("a", true), "inline") || asciiFallback("a\nb") != "a_b" {
		t.Fatal("inline")
	}
}

func TestSameOrigin(t *testing.T) {
	if !sameOrigin("http://board:8070", "board:8070") || !sameOrigin("https://Board:8070/x", "board:8070") {
		t.Fatal("same")
	}
	for _, o := range []string{"null", "http://evil", "ftp://board:8070", "://", "http://board:8071"} {
		if sameOrigin(o, "board:8070") {
			t.Errorf("%q", o)
		}
	}
}

func TestSmallHelpers(t *testing.T) {
	if permName(fsys.PermWrite) != "write" || permName(fsys.PermRead) != "read" || permName(fsys.PermNone) != "none" {
		t.Fatal("permName")
	}
	s := shareFromBody(shareBody{Name: "m", Protocols: []string{"http"}, Grants: map[string]string{"bob": "read"}})
	if s.Grants["bob"] != "read" || s.Protocols[0] != "http" {
		t.Fatal("shareFromBody")
	}
	if filePath("/a/b") != "a/b" {
		t.Fatal("filePath")
	}
	if _, err := parseNonNegative("12"); err != nil {
		t.Fatal("parseNonNegative")
	}
}

func BenchmarkDecodeJSON(b *testing.B) {
	for b.Loop() {
		var v renameRequest
		_ = decodeJSON(strings.NewReader(`{"from":"a/b.txt","to":"a/c.txt"}`), &v)
	}
}

func BenchmarkParseContentRange(b *testing.B) {
	for b.Loop() {
		_, _ = parseContentRange("bytes 8388608-16777215/104857600")
	}
}

func BenchmarkParseNonNegative(b *testing.B) {
	for b.Loop() {
		_, _ = parseNonNegative("104857600")
	}
}

func BenchmarkMediaType(b *testing.B) {
	for b.Loop() {
		_, _ = mediaType("holiday/IMG_0001.JPG")
	}
}

func BenchmarkContentDisposition(b *testing.B) {
	for b.Loop() {
		_ = contentDisposition("Wakacje 2026 — film.mp4", true)
	}
}

func BenchmarkAsciiFallback(b *testing.B) {
	for b.Loop() {
		_ = asciiFallback("Wakacje 2026 — film.mp4")
	}
}

func BenchmarkSameOrigin(b *testing.B) {
	for b.Loop() {
		_ = sameOrigin("http://192.168.1.20:8070", "192.168.1.20:8070")
	}
}

func BenchmarkPermName(b *testing.B) {
	for b.Loop() {
		_ = permName(fsys.PermRead)
	}
}

func BenchmarkShareFromBody(b *testing.B) {
	body := shareBody{Name: "m", Drive: "d", Protocols: []string{"http", "ftp"}, Grants: map[string]string{"bob": "read"}}
	for b.Loop() {
		_ = shareFromBody(body)
	}
}

func BenchmarkFilePath(b *testing.B) {
	for b.Loop() {
		_ = filePath("/photos/2026/a.jpg")
	}
}
