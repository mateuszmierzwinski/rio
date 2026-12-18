package sessions

import (
	"crypto/rand"
	"crypto/sha256"
	"encoding/base64"
	"sync"
	"time"
)

// memory is Store in memory.
type memory struct {
	mu     sync.Mutex // protects byKey
	clock  Clock
	policy Policy
	byKey  map[[sha256.Size]byte]*session
	next   uint64 // the next session's seq
}

// New is an in-memory session store.
func New(clock Clock, policy Policy) Store {
	return &memory{clock: clock, policy: policy, byKey: map[[sha256.Size]byte]*session{}}
}

func (m *memory) Create(user string) (string, error) {
	raw := make([]byte, tokenBytes)
	if _, err := rand.Read(raw); err != nil {
		return "", ErrRandom
	}
	token := base64.RawURLEncoding.EncodeToString(raw)
	now := m.clock.Now()
	m.mu.Lock()
	defer m.mu.Unlock()
	m.expire(now)
	m.evictFor(user)
	m.next++
	m.byKey[digest(token)] = &session{user: user, created: now, lastSeen: now, seq: m.next}
	return token, nil
}

func (m *memory) Lookup(token string) (string, bool) {
	if !TokenShapeOK(token) {
		return "", false
	}
	now := m.clock.Now()
	m.mu.Lock()
	defer m.mu.Unlock()
	k := digest(token)
	s, ok := m.byKey[k]
	if !ok {
		return "", false
	}
	if m.dead(s, now) {
		delete(m.byKey, k)
		return "", false
	}
	s.lastSeen = now
	return s.user, true
}

// dead reports whether a session has passed either expiry.
func (m *memory) dead(s *session, now time.Time) bool {
	return now.Sub(s.lastSeen) >= m.policy.Idle || now.Sub(s.created) >= m.policy.Absolute
}

func (m *memory) Delete(token string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	delete(m.byKey, digest(token))
}

func (m *memory) DeleteUser(user string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	for k, s := range m.byKey {
		if s.user == user {
			delete(m.byKey, k)
		}
	}
}

// expire drops dead sessions; the caller holds mu.
func (m *memory) expire(now time.Time) {
	for k, s := range m.byKey {
		if m.dead(s, now) {
			delete(m.byKey, k)
		}
	}
}

// evictFor makes room for one more session of user: the user's oldest
// beyond MaxPerUser, then the table's oldest beyond MaxTotal. The caller
// holds mu.
func (m *memory) evictFor(user string) {
	for m.count(user) >= m.policy.MaxPerUser {
		m.dropOldest(user)
	}
	for len(m.byKey) >= m.policy.MaxTotal {
		m.dropOldest("")
	}
}

// count is how many sessions user has; the caller holds mu.
func (m *memory) count(user string) int {
	n := 0
	for _, s := range m.byKey {
		if s.user == user {
			n++
		}
	}
	return n
}

// dropOldest removes the oldest session (of user, or of anyone for "").
func (m *memory) dropOldest(user string) {
	var oldest [sha256.Size]byte
	var at uint64
	found := false
	for k, s := range m.byKey {
		if (user == "" || s.user == user) && (!found || s.seq < at) {
			oldest, at, found = k, s.seq, true
		}
	}
	if found {
		delete(m.byKey, oldest)
	}
}
