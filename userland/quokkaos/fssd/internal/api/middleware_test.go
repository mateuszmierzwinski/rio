package api

import (
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestSecurityHeadersEverywhere(t *testing.T) {
	h := newHarness(t)
	for _, p := range []string{"/", "/api/setup", "/healthz", "/nowhere", "/files/x/y"} {
		hd := h.call(http.MethodGet, p, "", nil).Header()
		if hd.Get("X-Content-Type-Options") != "nosniff" || hd.Get("X-Frame-Options") != "DENY" ||
			hd.Get("Referrer-Policy") != "no-referrer" || hd.Get("Content-Security-Policy") == "" {
			t.Errorf("%s: %v", p, hd)
		}
	}
	if h.call(http.MethodGet, "/api/setup", "", nil).Header().Get("Cache-Control") != "no-store" {
		t.Fatal("API cacheable")
	}
}

func TestCSRFGuard(t *testing.T) {
	h := newHarness(t)
	body := `{"name":"admin","password":"password1"}`
	req := httptest.NewRequest(http.MethodPost, "/api/setup", strings.NewReader(body))
	expect(t, h.raw(req), http.StatusForbidden)
	req = httptest.NewRequest(http.MethodPost, "/api/setup", strings.NewReader(body))
	req.Header.Set("X-FSSD", "1")
	req.Header.Set("Origin", "http://evil.example")
	expect(t, h.raw(req), http.StatusForbidden)
	req = httptest.NewRequest(http.MethodPost, "/api/setup", strings.NewReader(body))
	req.Header.Set("X-FSSD", "1")
	req.Header.Set("Referer", "http://evil.example/page")
	expect(t, h.raw(req), http.StatusForbidden)
	req = httptest.NewRequest(http.MethodPost, "/api/setup", strings.NewReader(body))
	req.Header.Set("X-FSSD", "1")
	req.Header.Set("Origin", "http://example.com")
	expect(t, h.raw(req), http.StatusCreated)
}

func TestPrincipalOfMissing(t *testing.T) {
	c, _ := testContext()
	if principalOf(c).User != "" {
		t.Fatal("principal without session")
	}
	if !safeMethod(http.MethodHead) || safeMethod(http.MethodPost) {
		t.Fatal("safeMethod")
	}
}
