package api

import (
	"net/http"
	"testing"
)

func TestSessionCookieFlags(t *testing.T) {
	h := newHarness(t)
	rec := h.call(http.MethodPost, "/api/setup", "", credentialsRequest{Name: "admin", Password: "password1"})
	for _, c := range rec.Result().Cookies() {
		if c.Name == sessionCookie && (!c.HttpOnly || c.SameSite != http.SameSiteStrictMode || c.Path != "/") {
			t.Fatalf("%+v", c)
		}
	}
	out := h.call(http.MethodDelete, "/api/session", cookieOf(rec), nil)
	for _, c := range out.Result().Cookies() {
		if c.Name == sessionCookie && c.MaxAge >= 0 {
			t.Fatal("logout did not clear the cookie")
		}
	}
}
