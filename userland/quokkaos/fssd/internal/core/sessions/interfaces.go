// Package sessions is the panel's sign-in sessions: random 256-bit tokens
// held in memory (a restart signs everybody out), with an idle and an
// absolute expiry. Only a SHA-256 of each token is kept, so the table
// itself holds no usable cookie.
package sessions

import "time"

// Clock is the time sessions expire by.
type Clock interface {
	Now() time.Time
}

// Store holds the sessions.
type Store interface {
	// Create starts a session for user and returns its token (the cookie).
	Create(user string) (string, error)
	// Lookup is the user of a live session, refreshing its idle timer.
	Lookup(token string) (string, bool)
	// Delete ends one session (sign-out).
	Delete(token string)
	// DeleteUser ends every session of a user (password reset, deletion).
	DeleteUser(user string)
}
