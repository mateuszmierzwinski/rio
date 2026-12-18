package api

import (
	"net/http"
	"testing"
)

func TestDrivesEndpoints(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	d := decode[drivesResponse](t, h.call(http.MethodGet, "/api/drives", a, nil))
	if len(d.Drives) != 2 || !d.Drives[0].Mounted {
		t.Fatalf("%+v", d)
	}
	expect(t, h.call(http.MethodPost, "/api/drives/spare/mount", a, mountRequest{}), http.StatusForbidden)
	expect(t, h.call(http.MethodPost, "/api/drives/spare/mount", a, "x"), http.StatusBadRequest)
	expect(t, h.call(http.MethodPost, "/api/drives/data/mount", a, mountRequest{}), http.StatusConflict)
	expect(t, h.call(http.MethodPost, "/api/drives/data/unmount", a, nil), http.StatusConflict)
	expect(t, h.call(http.MethodPost, "/api/drives/ghost/unmount", a, nil), http.StatusNotFound)
	expect(t, h.call(http.MethodPut, "/api/drives/spare/automount", a, automountRequest{Automount: true}), http.StatusOK)
	expect(t, h.call(http.MethodPut, "/api/drives/spare/automount", a, 1), http.StatusBadRequest)
	dirs := decode[dirsResponse](t, h.call(http.MethodGet, "/api/drives/data/dirs?path=", a, nil))
	if len(dirs.Dirs) != 1 || dirs.Dirs[0] != "media" {
		t.Fatalf("%+v", dirs)
	}
	expect(t, h.call(http.MethodGet, "/api/drives/spare/dirs", a, nil), http.StatusConflict)
	expect(t, h.call(http.MethodGet, "/api/drives/data/dirs?path=../..", a, nil), http.StatusBadRequest)
}
