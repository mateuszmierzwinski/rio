package api

import (
	"net/http"
	"strings"
	"testing"
)

func TestUsersCRUD(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	rec := h.call(http.MethodPost, "/api/users", a, userCreateRequest{credentialsRequest: credentialsRequest{Name: "bob", Password: "password1"}})
	expect(t, rec, http.StatusCreated)
	created := decode[userCreatedResponse](t, rec)
	if created.S3.Secret == "" {
		t.Fatal("secret not shown on creation")
	}
	list := h.call(http.MethodGet, "/api/users", a, nil)
	if strings.Contains(list.Body.String(), created.S3.Secret) || strings.Contains(list.Body.String(), "h:password1") {
		t.Fatal("secret or hash in the user list")
	}
	if len(decode[usersResponse](t, list).Users) != 2 {
		t.Fatal("list")
	}
	expect(t, h.call(http.MethodPatch, "/api/users/bob", a, userUpdateRequest{Admin: true}), http.StatusOK)
	expect(t, h.call(http.MethodPut, "/api/users/bob/password", a, passwordResetRequest{Password: "password9"}), http.StatusOK)
	rot := decode[s3CredentialsResponse](t, h.call(http.MethodPost, "/api/users/bob/s3", a, nil))
	if rot.Secret == "" || rot.AccessKey == created.S3.AccessKey {
		t.Fatal("rotate")
	}
	expect(t, h.call(http.MethodDelete, "/api/users/bob", a, nil), http.StatusOK)
	expect(t, h.call(http.MethodDelete, "/api/users/bob", a, nil), http.StatusNotFound)
	expect(t, h.call(http.MethodDelete, "/api/users/admin", a, nil), http.StatusConflict)
}

func TestUsersErrors(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	expect(t, h.call(http.MethodPost, "/api/users", a, "x"), http.StatusBadRequest)
	expect(t, h.call(http.MethodPatch, "/api/users/ghost", a, userUpdateRequest{}), http.StatusNotFound)
	expect(t, h.call(http.MethodPatch, "/api/users/ghost", a, "x"), http.StatusBadRequest)
	expect(t, h.call(http.MethodPut, "/api/users/ghost/password", a, passwordResetRequest{Password: "password1"}), http.StatusNotFound)
	expect(t, h.call(http.MethodPut, "/api/users/ghost/password", a, 1), http.StatusBadRequest)
	expect(t, h.call(http.MethodPost, "/api/users/ghost/s3", a, nil), http.StatusNotFound)
}

func TestResetPasswordSignsUserOut(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	b := h.user(a, "bob")
	expect(t, h.call(http.MethodPut, "/api/users/bob/password", a, passwordResetRequest{Password: "password9"}), http.StatusOK)
	expect(t, h.call(http.MethodGet, "/api/session", b, nil), http.StatusUnauthorized)
}

func TestUsersAdminOnly(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	b := h.user(a, "bob")
	expect(t, h.call(http.MethodGet, "/api/users", b, nil), http.StatusForbidden)
	expect(t, h.call(http.MethodDelete, "/api/users/admin", b, nil), http.StatusForbidden)
}
