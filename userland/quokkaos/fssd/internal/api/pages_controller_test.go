package api

import (
	"net/http"
	"testing"
)

func TestPageGating(t *testing.T) {
	h := newHarness(t)
	rec := h.call(http.MethodGet, "/", "", nil)
	if rec.Code != http.StatusSeeOther || rec.Header().Get("Location") != "/setup" {
		t.Fatalf("%d %v", rec.Code, rec.Header())
	}
	if rec := h.call(http.MethodGet, "/login", "", nil); rec.Header().Get("Location") != "/setup" {
		t.Fatal("login before setup")
	}
	expect(t, h.call(http.MethodGet, "/setup", "", nil), http.StatusOK)
	a := h.admin()
	if rec := h.call(http.MethodGet, "/setup", "", nil); rec.Header().Get("Location") != "/login" {
		t.Fatal("setup after setup")
	}
	if rec := h.call(http.MethodGet, "/drives", "", nil); rec.Header().Get("Location") != "/login" {
		t.Fatal("app page without session")
	}
	expect(t, h.call(http.MethodGet, "/drives", a, nil), http.StatusOK)
	expect(t, h.call(http.MethodGet, "/login", "", nil), http.StatusOK)
}

func TestStaticAndHealth(t *testing.T) {
	h := newHarness(t)
	rec := h.call(http.MethodGet, "/static/css/a.css", "", nil)
	expect(t, rec, http.StatusOK)
	if rec.Header().Get("Content-Type") != "text/css; charset=utf-8" {
		t.Fatal("type")
	}
	expect(t, h.call(http.MethodGet, "/static/secret.go", "", nil), http.StatusNotFound)
	expect(t, h.call(http.MethodGet, "/static/css/", "", nil), http.StatusNotFound)
	expect(t, h.call(http.MethodGet, "/static/../app.html", "", nil), http.StatusNotFound)
	rec = h.call(http.MethodGet, "/healthz", "", nil)
	if rec.Code != http.StatusOK || rec.Body.String() != "ok\n" {
		t.Fatal("healthz")
	}
	expect(t, h.call(http.MethodGet, "/nowhere", "", nil), http.StatusNotFound)
}
