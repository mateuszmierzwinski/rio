package passwords

import "errors"

// ErrMismatch is a password that does not match the hash.
var ErrMismatch = errors.New("passwords: mismatch")

// ErrTooLong is a password over bcrypt's 72-byte limit.
var ErrTooLong = errors.New("passwords: longer than 72 bytes")
