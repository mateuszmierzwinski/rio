package ftp

import "sync"

// connLimiter caps sessions in total and per peer address.
type connLimiter struct {
	mu       sync.Mutex // protects total and perIP
	total    int
	perIP    map[string]int
	maxTotal int
	maxPerIP int
}

// newConnLimiter is an empty limiter with the given caps.
func newConnLimiter(maxTotal, maxPerIP int) *connLimiter {
	return &connLimiter{perIP: make(map[string]int), maxTotal: maxTotal, maxPerIP: maxPerIP}
}

// acquire takes a slot for ip, reporting false when either cap is reached.
func (l *connLimiter) acquire(ip string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.total >= l.maxTotal || l.perIP[ip] >= l.maxPerIP {
		return false
	}
	l.total++
	l.perIP[ip]++
	return true
}

// release gives back a slot taken by acquire.
func (l *connLimiter) release(ip string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.total--
	if l.perIP[ip]--; l.perIP[ip] <= 0 {
		delete(l.perIP, ip)
	}
}
