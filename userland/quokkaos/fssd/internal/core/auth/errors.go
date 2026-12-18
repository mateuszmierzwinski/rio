package auth

import "errors"

// The answers a sign-in can get besides success.
var (
	// ErrDenied is a wrong user, a wrong password or an unknown key — one
	// error for all, so the answer does not say which names exist.
	ErrDenied = errors.New("access denied")
	// ErrLocked is too many recent failures from this address for this user.
	ErrLocked = errors.New("too many failed attempts; try again later")
)
