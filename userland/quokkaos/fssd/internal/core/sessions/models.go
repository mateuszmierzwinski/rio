package sessions

import "time"

// Policy is the sessions' limits.
type Policy struct {
	Idle     time.Duration
	Absolute time.Duration
	// MaxTotal and MaxPerUser bound the table (oldest evicted first).
	MaxTotal   int
	MaxPerUser int
}

// DefaultPolicy is the session policy: 30 minutes idle, 12 hours at most.
func DefaultPolicy() Policy {
	return Policy{Idle: 30 * time.Minute, Absolute: 12 * time.Hour, MaxTotal: 1024, MaxPerUser: 16}
}

// session is one sign-in.
type session struct {
	user     string
	created  time.Time
	lastSeen time.Time
	// seq orders sessions made in the same instant (eviction is oldest first).
	seq uint64
}
