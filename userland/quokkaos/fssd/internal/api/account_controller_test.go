package api

import (
	"net/http"
	"testing"
)

func TestChangePasswordEndsOtherSessions(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	other := h.login("admin", "password1")
	expect(t, h.call(http.MethodPut, "/api/account/password", a, passwordChangeRequest{Current: "nope", New: "password2"}), http.StatusForbidden)
	rec := h.call(http.MethodPut, "/api/account/password", a, passwordChangeRequest{Current: "password1", New: "password2"})
	expect(t, rec, http.StatusOK)
	expect(t, h.call(http.MethodGet, "/api/session", other, nil), http.StatusUnauthorized)
	expect(t, h.call(http.MethodGet, "/api/session", cookieOf(rec), nil), http.StatusOK)
	h.login("admin", "password2")
	expect(t, h.call(http.MethodPut, "/api/account/password", cookieOf(rec), "x"), http.StatusBadRequest)
	expect(t, h.call(http.MethodPut, "/api/account/password", "", passwordChangeRequest{}), http.StatusUnauthorized)
}
