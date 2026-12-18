package api

import (
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestProgressWrappers(t *testing.T) {
	rec := httptest.NewRecorder()
	w := newProgressWriter(rec)
	if n, err := w.Write([]byte("abc")); n != 3 || err != nil || rec.Body.String() != "abc" {
		t.Fatal("writer")
	}
	r := newProgressReader(rec, httptest.NewRequest(http.MethodPut, "/", strings.NewReader("xyz")))
	if b, _ := io.ReadAll(r); string(b) != "xyz" {
		t.Fatal("reader")
	}
}
