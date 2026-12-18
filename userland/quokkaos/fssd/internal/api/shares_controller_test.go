package api

import (
	"net/http"
	"testing"
)

func TestSharesCRUDAndBoot(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	h.share(a, map[string]string{"admin": "write"})
	l := decode[sharesResponse](t, h.call(http.MethodGet, "/api/shares", a, nil))
	if len(l.Shares) != 1 || l.Shares[0].Grants["admin"] != "write" {
		t.Fatalf("%+v", l)
	}
	upd := shareBody{Name: "media", Drive: "data", Path: "media", Protocols: []string{"http", "tftp"}}
	expect(t, h.call(http.MethodPut, "/api/shares/media", a, upd), http.StatusOK)
	expect(t, h.call(http.MethodPut, "/api/boot", a, bootRequest{Share: "media"}), http.StatusOK)
	if decode[sharesResponse](t, h.call(http.MethodGet, "/api/shares", a, nil)).BootShare != "media" {
		t.Fatal("boot")
	}
	expect(t, h.call(http.MethodPost, "/api/shares", a, shareBody{Name: "inner", Drive: "data", Path: "media/sub"}), http.StatusConflict)
	expect(t, h.call(http.MethodPost, "/api/shares", a, shareBody{Name: "../x", Drive: "data"}), http.StatusBadRequest)
	expect(t, h.call(http.MethodPost, "/api/shares", a, 1), http.StatusBadRequest)
	expect(t, h.call(http.MethodPut, "/api/shares/ghost", a, upd), http.StatusNotFound)
	expect(t, h.call(http.MethodPut, "/api/shares/ghost", a, 1), http.StatusBadRequest)
	expect(t, h.call(http.MethodPut, "/api/boot", a, bootRequest{Share: "ghost"}), http.StatusNotFound)
	expect(t, h.call(http.MethodPut, "/api/boot", a, 1), http.StatusBadRequest)
	expect(t, h.call(http.MethodDelete, "/api/shares/media", a, nil), http.StatusOK)
	expect(t, h.call(http.MethodDelete, "/api/shares/media", a, nil), http.StatusNotFound)
}
