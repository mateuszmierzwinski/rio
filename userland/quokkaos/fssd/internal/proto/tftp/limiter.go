package tftp

import (
	"net/netip"
	"sync"
)

// limiter caps concurrent transfers in total and per client IP, so a flood
// of read requests (or one machine retrying in a loop) cannot take every
// socket and every file handle the board has.
//
// mu protects total and perIP.
type limiter struct {
	mu       sync.Mutex
	total    int
	perIP    map[netip.Addr]int
	maxTotal int
	maxPerIP int
}

// newLimiter is an admitter allowing maxTotal transfers, maxPerIP per IP.
func newLimiter(maxTotal, maxPerIP int) admitter {
	return &limiter{perIP: make(map[netip.Addr]int), maxTotal: maxTotal, maxPerIP: maxPerIP}
}

// admit reserves a slot for ip when both caps allow it.
func (l *limiter) admit(ip netip.Addr) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.total >= l.maxTotal || l.perIP[ip] >= l.maxPerIP {
		return false
	}
	l.total++
	l.perIP[ip]++
	return true
}

// release gives back a slot; an IP with none left is forgotten, so the map
// stays as small as the set of clients currently transferring.
func (l *limiter) release(ip netip.Addr) {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.perIP[ip] == 0 {
		return
	}
	l.total--
	if l.perIP[ip]--; l.perIP[ip] == 0 {
		delete(l.perIP, ip)
	}
}
