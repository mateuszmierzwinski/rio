package api

import (
	"net/http"
	"testing"
)

func TestLoginLogoutCurrent(t *testing.T) {
	h := newHarness(t)
	h.admin()
	expect(t, h.call(http.MethodPost, "/api/session", "", credentialsRequest{Name: "admin", Password: "wrong"}), http.StatusUnauthorized)
	expect(t, h.call(http.MethodPost, "/api/session", "", credentialsRequest{Name: "ghost", Password: "wrong"}), http.StatusUnauthorized)
	c := h.login("admin", "password1")
	me := decode[sessionResponse](t, h.call(http.MethodGet, "/api/session", c, nil))
	if me.User != "admin" || !me.Admin {
		t.Fatalf("%+v", me)
	}
	expect(t, h.call(http.MethodDelete, "/api/session", c, nil), http.StatusOK)
	expect(t, h.call(http.MethodGet, "/api/session", c, nil), http.StatusUnauthorized)
	expect(t, h.call(http.MethodDelete, "/api/session", "", nil), http.StatusOK)
}

func TestLoginLockout(t *testing.T) {
	h := newHarness(t)
	h.admin()
	for range 5 {
		h.call(http.MethodPost, "/api/session", "", credentialsRequest{Name: "admin", Password: "wrong"})
	}
	expect(t, h.call(http.MethodPost, "/api/session", "", credentialsRequest{Name: "admin", Password: "password1"}), http.StatusTooManyRequests)
}

func TestLoginBadBody(t *testing.T) {
	h := newHarness(t)
	expect(t, h.call(http.MethodPost, "/api/session", "", "not an object"), http.StatusBadRequest)
}
