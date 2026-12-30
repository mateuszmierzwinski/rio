// SPDX-License-Identifier: MIT

package main

import (
	"fmt"
	"net"
	"net/http"
	"strings"
)

// parseAllowed reads -allow: networks separated by commas ("192.168.86.0/24,10.9.0.0/24").
// Empty allows everyone the listener can be reached by.
func parseAllowed(spec string) ([]*net.IPNet, error) {
	var nets []*net.IPNet
	for _, part := range strings.Split(spec, ",") {
		if part = strings.TrimSpace(part); part == "" {
			continue
		}
		_, n, err := net.ParseCIDR(part)
		if err != nil {
			return nil, fmt.Errorf("-allow %q: %w", part, err)
		}
		nets = append(nets, n)
	}
	return nets, nil
}

// onlyFrom answers only callers whose address lies in one of nets, and this
// machine itself: a panel listening on every interface (the local network and
// a VPN) is then not also the internet's, whatever else the machine is
// plugged into. The token is still asked of everyone it lets through.
func onlyFrom(nets []*net.IPNet, next http.Handler) http.Handler {
	if len(nets) == 0 {
		return next
	}
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		host, _, err := net.SplitHostPort(r.RemoteAddr)
		ip := net.ParseIP(host)
		if err != nil || ip == nil || !(ip.IsLoopback() || within(nets, ip)) {
			http.Error(w, "this panel is not served to your network", http.StatusForbidden)
			return
		}
		next.ServeHTTP(w, r)
	})
}

func within(nets []*net.IPNet, ip net.IP) bool {
	for _, n := range nets {
		if n.Contains(ip) {
			return true
		}
	}
	return false
}
