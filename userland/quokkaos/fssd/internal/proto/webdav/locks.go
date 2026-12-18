package webdav

import (
	"slices"
	"sync"
	"time"
)

// memLocks is the lock table in memory: locks do not survive a restart,
// which RFC 4918 allows (a client re-locks when its token is refused).
// Expired locks are dropped at the start of every operation, so the table
// never holds more than the caps however clients behave.
type memLocks struct {
	mu         sync.Mutex // protects byToken
	byToken    map[string]*lockInfo
	now        func() time.Time
	maxTotal   int
	maxPerUser int
}

// newLockTable is an empty table with the given caps.
func newLockTable(maxTotal, maxPerUser int, now func() time.Time) lockTable {
	return &memLocks{byToken: map[string]*lockInfo{}, now: now, maxTotal: maxTotal, maxPerUser: maxPerUser}
}

// purge drops expired locks. Called with mu held.
func (m *memLocks) purge() {
	t := m.now()
	for tok, l := range m.byToken {
		if !t.Before(l.Expires) {
			delete(m.byToken, tok)
		}
	}
}

func (m *memLocks) create(req lockRequest) (lockInfo, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.purge()
	if len(m.byToken) >= m.maxTotal || m.countOf(req.User) >= m.maxPerUser {
		return lockInfo{}, errTooManyLocks
	}
	for _, l := range m.byToken {
		if overlaps(l, req) && (req.Exclusive || l.Exclusive) {
			return lockInfo{}, errLockConflict
		}
	}
	l := &lockInfo{lockRequest: req, Token: newLockToken(), Expires: m.now().Add(req.Timeout)}
	m.byToken[l.Token] = l
	return *l, nil
}

// countOf is how many live locks a user holds. Called with mu held.
func (m *memLocks) countOf(user string) int {
	n := 0
	for _, l := range m.byToken {
		if l.User == user {
			n++
		}
	}
	return n
}

// overlaps reports whether a held lock and a requested one cover a common
// resource.
func overlaps(l *lockInfo, req lockRequest) bool {
	return coversKey(l, req.Root) || req.Infinite && isInside(l.Root, req.Root)
}

// coversKey reports whether a lock applies to key.
func coversKey(l *lockInfo, key string) bool {
	return l.Root == key || l.Infinite && isInside(key, l.Root)
}

func (m *memLocks) refresh(token, user, key string, timeout time.Duration) (lockInfo, error) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.purge()
	l, ok := m.byToken[token]
	if !ok || !coversKey(l, key) {
		return lockInfo{}, errNoSuchLock
	}
	if l.User != user {
		return lockInfo{}, errLockNotOwned
	}
	l.Timeout = timeout
	l.Expires = m.now().Add(timeout)
	return *l, nil
}

func (m *memLocks) unlock(token, user, key string) error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.purge()
	l, ok := m.byToken[token]
	if !ok || !coversKey(l, key) {
		return errNoSuchLock
	}
	if l.User != user {
		return errLockNotOwned
	}
	delete(m.byToken, token)
	return nil
}

func (m *memLocks) discover(key string) []lockInfo {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.purge()
	var out []lockInfo
	for _, l := range m.byToken {
		if coversKey(l, key) {
			out = append(out, *l)
		}
	}
	slices.SortFunc(out, func(a, b lockInfo) int { return a.Expires.Compare(b.Expires) })
	return out
}

func (m *memLocks) covers(token, key string) bool {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.purge()
	l, ok := m.byToken[token]
	return ok && coversKey(l, key)
}

// conflict checks a write against the locks: every lock root the write
// touches needs one of its locks' tokens submitted by that lock's owner
// (one suffices for a set of shared locks on the same root).
func (m *memLocks) conflict(scope writeScope, user string, tokens []string) (string, bool) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.purge()
	held := map[string]bool{}
	blocked := map[string]string{}
	for _, l := range m.byToken {
		if !relevant(l, scope) {
			continue
		}
		if l.User == user && slices.Contains(tokens, l.Token) {
			held[l.Root] = true
		} else {
			blocked[l.Root] = l.Href
		}
	}
	for root, href := range blocked {
		if !held[root] {
			return href, false
		}
	}
	return "", true
}

// relevant reports whether a lock constrains a write: it covers the
// resource, or lies beneath it (a subtree write), or is a depth-0 lock on
// the parent whose membership the write changes.
func relevant(l *lockInfo, s writeScope) bool {
	if coversKey(l, s.Key) || s.Subtree && isInside(l.Root, s.Key) {
		return true
	}
	return s.Membership && !l.Infinite && l.Root == parentKey(s.Key)
}

func (m *memLocks) removeTree(key string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	for tok, l := range m.byToken {
		if isInside(l.Root, key) {
			delete(m.byToken, tok)
		}
	}
}
