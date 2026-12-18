package protocols

import (
	"net/netip"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Bounds of the settings.
const (
	maxPort        = 65535
	minPassivePort = 1024
	maxPassiveSpan = 1000
	maxHostLen     = 253
	maxRegionLen   = 32
)

// Character sets: what a host name and an S3 region name may contain.
const (
	hostChars   = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-."
	regionChars = "abcdefghijklmnopqrstuvwxyz0123456789-"
)

// ValidPort reports whether p is a TCP/UDP port number.
func ValidPort(p int) bool { return p >= 1 && p <= maxPort }

// ValidPassive reports whether [lo, hi] is a usable passive range.
func ValidPassive(lo, hi int) bool {
	return lo >= minPassivePort && hi <= maxPort && lo <= hi && hi-lo < maxPassiveSpan
}

// ValidHost reports whether h is empty, an IPv4 address, or a host name of
// letters, digits, '-' and '.' (FTP's PASV answer carries an IPv4 address;
// a name is resolved by the FTP server).
func ValidHost(h string) bool {
	if h == "" {
		return true
	}
	if a, err := netip.ParseAddr(h); err == nil {
		return a.Is4()
	}
	if len(h) > maxHostLen || h[0] == '-' || h[0] == '.' {
		return false
	}
	return strings.Trim(h, hostChars) == ""
}

// ValidRegion reports whether r is an S3 region name ("us-east-1").
func ValidRegion(r string) bool {
	if r == "" || len(r) > maxRegionLen {
		return false
	}
	return strings.Trim(r, regionChars) == ""
}

// PortsInUse is every port the other protocols (not p) and the panel
// occupy, FTP's passive range included.
func PortsInUse(all map[shares.Protocol]config.ProtocolConfig, p shares.Protocol, reserved []int) map[int]bool {
	used := map[int]bool{}
	for _, r := range reserved {
		used[r] = true
	}
	for q, c := range all {
		if q == p {
			continue
		}
		used[c.Port] = true
		if q == shares.FTP {
			for port := c.PassiveMin; port <= c.PassiveMax && port-c.PassiveMin < maxPassiveSpan; port++ {
				used[port] = true
			}
		}
	}
	return used
}

// RangeFree reports whether no port in [lo, hi] is in used.
func RangeFree(lo, hi int, used map[int]bool) bool {
	for port := lo; port <= hi; port++ {
		if used[port] {
			return false
		}
	}
	return true
}

// supervised reports whether p is a protocol with global settings.
func supervised(p shares.Protocol) bool {
	for _, q := range config.Supervised {
		if q == p {
			return true
		}
	}
	return false
}
