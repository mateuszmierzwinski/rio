package rfb

import (
	"sync"
	"time"
)

// lockout counts failed authentications per remote address and refuses
// an address that has failed too often, for a while: the VNC password is
// eight bytes at most, so guessing must be slow (the RealVNC/TightVNC
// brute-force class).
type lockout struct {
	mu       sync.Mutex // protects failures and until
	allowed  int
	period   time.Duration
	failures map[string]int
	until    map[string]time.Time
	now      func() time.Time
}

func newLockout(allowed int, period time.Duration, now func() time.Time) *lockout {
	return &lockout{allowed: allowed, period: period, failures: map[string]int{},
		until: map[string]time.Time{}, now: now}
}

// locked says whether `addr` is refused now; an expired lockout is lifted.
func (l *lockout) locked(addr string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	t, ok := l.until[addr]
	if ok && l.now().After(t) {
		delete(l.until, addr)
		delete(l.failures, addr)
		return false
	}
	return ok
}

// failed records a failure; the `allowed`-th starts a lockout.
func (l *lockout) failed(addr string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.failures[addr]++
	if l.failures[addr] >= l.allowed {
		l.until[addr] = l.now().Add(l.period)
	}
}

// succeeded forgets an address's failures.
func (l *lockout) succeeded(addr string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	delete(l.failures, addr)
}
