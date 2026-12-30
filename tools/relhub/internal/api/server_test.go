// SPDX-License-Identifier: MIT

package api

import (
	"net/http"
	"testing"
	"time"
)

func TestServerCarriesEveryLimit(t *testing.T) {
	limits := Limits{ReadHeader: time.Second, Read: 2 * time.Second, Write: 3 * time.Second, Idle: 4 * time.Second}
	server := Server(http.NotFoundHandler(), limits)
	if server.ReadHeaderTimeout != time.Second || server.ReadTimeout != 2*time.Second ||
		server.WriteTimeout != 3*time.Second || server.IdleTimeout != 4*time.Second || server.MaxHeaderBytes != maxHeader {
		t.Fatalf("server: %+v", server)
	}
}

func TestDefaultLimitsLeaveNoPhaseUnbounded(t *testing.T) {
	limits := DefaultLimits()
	for name, limit := range map[string]time.Duration{"header": limits.ReadHeader, "read": limits.Read, "write": limits.Write, "idle": limits.Idle} {
		if limit <= 0 {
			t.Errorf("the %s phase has no limit", name)
		}
	}
}
