package api

import (
	"net/http"
	"testing"
)

func TestProtocolsEndpoints(t *testing.T) {
	h := newHarness(t)
	a := h.admin()
	l := decode[protocolsResponse](t, h.call(http.MethodGet, "/api/protocols", a, nil))
	if len(l.Protocols) != 4 || l.Protocols[0].Protocol != "ftp" || l.Protocols[0].State != "running" || l.Protocols[1].State != "stopped" {
		t.Fatalf("%+v", l)
	}
	expect(t, h.call(http.MethodPut, "/api/protocols/webdav", a, protocolSettings{Enabled: true, Port: 8081}), http.StatusOK)
	expect(t, h.call(http.MethodPut, "/api/protocols/webdav", a, protocolSettings{Port: 8070}), http.StatusConflict)
	expect(t, h.call(http.MethodPut, "/api/protocols/http", a, protocolSettings{Port: 1}), http.StatusNotFound)
	expect(t, h.call(http.MethodPut, "/api/protocols/ftp", a, 1), http.StatusBadRequest)
}
