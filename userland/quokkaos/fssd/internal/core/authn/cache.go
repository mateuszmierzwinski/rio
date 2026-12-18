package authn

import (
	"crypto/sha256"
	"crypto/subtle"
	"sync"
	"time"
)

// successCache remembers recent successful password checks by HMAC key.
type successCache struct {
	mu      sync.Mutex // protects entries
	max     int
	entries map[[sha256.Size]byte]cached
}

func newSuccessCache(max int) *successCache {
	return &successCache{max: max, entries: map[[sha256.Size]byte]cached{}}
}

// hit reports whether k was a success for user against hash and is fresh.
func (c *successCache) hit(k [sha256.Size]byte, user, hash string, now time.Time) bool {
	c.mu.Lock()
	defer c.mu.Unlock()
	e, ok := c.entries[k]
	if !ok {
		return false
	}
	if !now.Before(e.expires) {
		delete(c.entries, k)
		return false
	}
	return e.user == user && subtle.ConstantTimeCompare([]byte(e.hash), []byte(hash)) == 1
}

// store remembers a success, evicting expired entries when full and
// emptying the table if it is still full (it is a cache: losing it costs
// one bcrypt per user, nothing more).
func (c *successCache) store(k [sha256.Size]byte, e cached, now time.Time) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(c.entries) >= c.max {
		for key, v := range c.entries {
			if !now.Before(v.expires) {
				delete(c.entries, key)
			}
		}
	}
	if len(c.entries) >= c.max {
		c.entries = map[[sha256.Size]byte]cached{}
	}
	c.entries[k] = e
}
