package authn

import (
	"sync"
	"time"
)

// lockout counts failures per (address, user) and per address, and locks a
// key once it reaches its limit within the window.
type lockout struct {
	mu     sync.Mutex // protects counts
	policy Policy
	counts map[string]*failures
}

func newLockout(p Policy) *lockout {
	return &lockout{policy: p, counts: map[string]*failures{}}
}

// locked reports whether either the pair or the address is locked now.
func (l *lockout) locked(from, user string, now time.Time) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	return l.isLocked(pairKey(from, user), now) || l.isLocked(addressKey(from), now)
}

// isLocked reports whether key is locked; the caller holds mu.
func (l *lockout) isLocked(key string, now time.Time) bool {
	f, ok := l.counts[key]
	return ok && now.Before(f.lockedUntil)
}

// fail records one failure against the pair and the address.
func (l *lockout) fail(from, user string, now time.Time) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.makeRoom(now)
	l.count(pairKey(from, user), l.policy.PerPair, now)
	l.count(addressKey(from), l.policy.PerAddress, now)
}

// count adds a failure to key and locks it at limit; the caller holds mu.
func (l *lockout) count(key string, limit int, now time.Time) {
	f, ok := l.counts[key]
	if !ok || now.Sub(f.first) > l.policy.Window {
		if ok && now.Before(f.lockedUntil) {
			return // still locked: the lock is not extended by more guesses
		}
		f = &failures{first: now}
		l.counts[key] = f
	}
	f.count++
	if f.count >= limit {
		f.lockedUntil = now.Add(l.policy.LockFor)
	}
}

// succeed forgets the pair's failures (the address's stay counted, so one
// good login cannot launder twenty guesses at other names).
func (l *lockout) succeed(from, user string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	delete(l.counts, pairKey(from, user))
}

// makeRoom keeps the table bounded: expired entries go first, then entries
// that are not locked. A lock is never dropped to make room, so flooding the
// table from many addresses cannot unlock a target. The caller holds mu.
func (l *lockout) makeRoom(now time.Time) {
	if len(l.counts) < l.policy.MaxTracked {
		return
	}
	for k, f := range l.counts {
		if now.Sub(f.first) > l.policy.Window && !now.Before(f.lockedUntil) {
			delete(l.counts, k)
		}
	}
	for k, f := range l.counts {
		if len(l.counts) < l.policy.MaxTracked {
			return
		}
		if !now.Before(f.lockedUntil) {
			delete(l.counts, k)
		}
	}
}
