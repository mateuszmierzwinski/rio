package api

import (
	"net/http"
	"testing"
)

func TestSetupOneShot(t *testing.T) {
	h := newHarness(t)
	st := decode[setupStatusResponse](t, h.call(http.MethodGet, "/api/setup", "", nil))
	if !st.Needed {
		t.Fatal("fresh install needs setup")
	}
	rec := h.call(http.MethodPost, "/api/setup", "", credentialsRequest{Name: "admin", Password: "password1"})
	expect(t, rec, http.StatusCreated)
	r := decode[setupResponse](t, rec)
	if !r.Admin || r.S3.Secret == "" || cookieOf(rec) == "" {
		t.Fatalf("%+v", r)
	}
	expect(t, h.call(http.MethodPost, "/api/setup", "", credentialsRequest{Name: "evil", Password: "password1"}), http.StatusConflict)
	if decode[setupStatusResponse](t, h.call(http.MethodGet, "/api/setup", "", nil)).Needed {
		t.Fatal("still needed")
	}
}

func TestSetupValidation(t *testing.T) {
	h := newHarness(t)
	expect(t, h.call(http.MethodPost, "/api/setup", "", credentialsRequest{Name: "Bad Name", Password: "password1"}), http.StatusBadRequest)
	expect(t, h.call(http.MethodPost, "/api/setup", "", credentialsRequest{Name: "admin", Password: "x"}), http.StatusBadRequest)
	expect(t, h.call(http.MethodPost, "/api/setup", "", map[string]string{"name": "a", "unknown": "x"}), http.StatusBadRequest)
}
