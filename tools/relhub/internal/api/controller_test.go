// SPDX-License-Identifier: MIT

package api

import (
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestEveryAnswerIsHardened(t *testing.T) {
	r := newRig(t, "", Config{})
	for _, path := range []string{"/", "/healthz", "/api/index.json", "/nowhere"} {
		header := r.get(path).Header()
		if header.Get("X-Content-Type-Options") != "nosniff" || header.Get("X-Frame-Options") != "DENY" ||
			!strings.Contains(header.Get("Content-Security-Policy"), "default-src 'none'") {
			t.Errorf("%s: headers %v", path, header)
		}
	}
}

func TestUnknownPathsAndMethods(t *testing.T) {
	r := newRig(t, "", Config{})
	if code := r.get("/nowhere").Code; code != http.StatusNotFound {
		t.Errorf("unknown path: %d", code)
	}
	for _, path := range []string{"/dl/", "/dl/editor/", "/p/", "/web/index.html", "/api/"} {
		if code := r.get(path).Code; code != http.StatusNotFound {
			t.Errorf("%s (no listing expected): %d", path, code)
		}
	}
	if code := r.do(httptest.NewRequest(http.MethodPost, "/", nil)).Code; code != http.StatusMethodNotAllowed {
		t.Errorf("POST /: %d", code)
	}
	if code := r.do(httptest.NewRequest(http.MethodDelete, "/dl/editor/1.1.5/riscv64", nil)).Code; code != http.StatusMethodNotAllowed {
		t.Errorf("DELETE of a release: %d", code)
	}
}

func TestOnlyFromServesTheNamedNetworksAndThisMachine(t *testing.T) {
	_, lan, _ := net.ParseCIDR("192.168.86.0/24")
	r := newRig(t, "", Config{Allowed: []*net.IPNet{lan}})
	cases := map[string]int{
		"192.168.86.20:5000": http.StatusOK,
		"127.0.0.1:5000":     http.StatusOK,
		"[::1]:5000":         http.StatusOK,
		"203.0.113.9:5000":   http.StatusForbidden,
		"garbage":            http.StatusForbidden,
	}
	for remote, want := range cases {
		request := httptest.NewRequest(http.MethodGet, "/healthz", nil)
		request.RemoteAddr = remote
		if got := r.do(request).Code; got != want {
			t.Errorf("%s: got %d, want %d", remote, got, want)
		}
	}
}

func TestWithoutAllowEveryoneReachingTheListenerIsServed(t *testing.T) {
	r := newRig(t, "", Config{})
	request := httptest.NewRequest(http.MethodGet, "/healthz", nil)
	request.RemoteAddr = "203.0.113.9:5000"
	if got := r.do(request).Code; got != http.StatusOK {
		t.Fatalf("got %d", got)
	}
}
