package authn

import "time"

// Policy is the lockout and cache tuning. DefaultPolicy is fssd's.
type Policy struct {
	// CacheTTL is how long a successful password check is remembered.
	CacheTTL time.Duration
	// Window is how far back failures are counted.
	Window time.Duration
	// LockFor is how long a lock lasts.
	LockFor time.Duration
	// PerPair is the failures allowed per (address, user) in Window.
	PerPair int
	// PerAddress is the failures allowed per address in Window, any user.
	PerAddress int
	// MaxTracked bounds the failure and cache tables (memory, Rule 25 DoS).
	MaxTracked int
}

// DefaultPolicy is the lockout and cache policy: 5 failures per (address,
// user) or 20 per address within 15 minutes,
// lock it for 15 minutes; a success is cached for 5 minutes.
func DefaultPolicy() Policy {
	return Policy{
		CacheTTL:   5 * time.Minute,
		Window:     15 * time.Minute,
		LockFor:    15 * time.Minute,
		PerPair:    5,
		PerAddress: 20,
		MaxTracked: 10000,
	}
}

// failures counts recent failures for one key.
type failures struct {
	count       int
	first       time.Time
	lockedUntil time.Time
}

// cached is a remembered successful check. hash is the bcrypt hash it was
// checked against: a changed password (or a deleted user) no longer matches.
type cached struct {
	user    string
	hash    string
	expires time.Time
}
