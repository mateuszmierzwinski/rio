package api

import (
	"net/http"
	"testing"
)

func TestDashboardAdminAndUser(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	b := h.user(a, "bob")
	h.share(a, map[string]string{"bob": "read"})
	ad := decode[dashboardResponse](t, h.call(http.MethodGet, "/api/dashboard", a, nil))
	if !ad.Admin || len(ad.Drives) != 2 || ad.ShareCount != 1 || len(ad.Protocols) != 4 || len(ad.MyShares) != 0 {
		t.Fatalf("admin view %+v", ad)
	}
	bd := decode[dashboardResponse](t, h.call(http.MethodGet, "/api/dashboard", b, nil))
	if bd.Admin || len(bd.Drives) != 0 || len(bd.Protocols) != 0 || len(bd.MyShares) != 1 || bd.MyShares[0].Perm != "read" {
		t.Fatalf("user view %+v", bd)
	}
}
