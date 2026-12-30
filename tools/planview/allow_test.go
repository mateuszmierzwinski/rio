// SPDX-License-Identifier: MIT

package main

import (
	"net/http"
	"net/http/httptest"
	"testing"
)

func TestParseAllowed(t *testing.T) {
	nets, err := parseAllowed(" 192.168.86.0/24, 10.9.0.0/24 ,")
	if err != nil || len(nets) != 2 || nets[1].String() != "10.9.0.0/24" {
		t.Fatalf("nets = %v, %v", nets, err)
	}
	if nets, err := parseAllowed(""); err != nil || nets != nil {
		t.Errorf("no list allows everyone: %v %v", nets, err)
	}
	for _, bad := range []string{"192.168.86.0", "not a network", "10.9.0.0/99"} {
		if _, err := parseAllowed(bad); err == nil {
			t.Errorf("%q was taken for a network", bad)
		}
	}
}

// A caller from another network gets nothing, token or not: not the page, not a hint of what is there.
func TestCVEOnlyTheAllowedNetworksAreServed(t *testing.T) {
	nets, _ := parseAllowed("192.168.86.0/24,10.9.0.0/24")
	h := onlyFrom(nets, http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write([]byte("the plan")) }))
	for from, want := range map[string]int{"192.168.86.33:5000": http.StatusOK, "10.9.0.7:5000": http.StatusOK, "127.0.0.1:5000": http.StatusOK,
		"[::1]:5000": http.StatusOK, "203.0.113.9:5000": http.StatusForbidden, "192.168.87.1:5000": http.StatusForbidden,
		"10.9.1.1:5000": http.StatusForbidden, "nonsense": http.StatusForbidden, "": http.StatusForbidden} {
		r := httptest.NewRequest(http.MethodGet, "/", nil)
		r.RemoteAddr = from
		w := httptest.NewRecorder()
		h.ServeHTTP(w, r)
		if w.Code != want {
			t.Errorf("from %q: %d, want %d", from, w.Code, want)
		}
		if want == http.StatusForbidden && w.Body.String() == "the plan" {
			t.Errorf("from %q: the page was served", from)
		}
	}
	open := onlyFrom(nil, http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) { w.WriteHeader(http.StatusTeapot) }))
	w := httptest.NewRecorder()
	open.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/", nil))
	if w.Code != http.StatusTeapot {
		t.Errorf("no list: %d", w.Code)
	}
}
