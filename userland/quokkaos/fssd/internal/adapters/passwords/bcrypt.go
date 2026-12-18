// Package passwords is password hashing with bcrypt at cost 10: about half
// a second on the board's U74, which is the budget for a sign-in there (and
// why the Authenticator caches a success rather than re-hashing).
package passwords

import "golang.org/x/crypto/bcrypt"

// Cost is the bcrypt work factor (fssd/CLAUDE.md: the board is slow).
const Cost = 10

// maxPasswordBytes is bcrypt's input limit; longer input is refused, not
// silently truncated (two passwords sharing 72 bytes would both match).
const maxPasswordBytes = 72

// bcryptHasher hashes and checks passwords with bcrypt.
type bcryptHasher struct{}

// New is the bcrypt hasher.
func New() Hasher { return bcryptHasher{} }

// Hash is a bcrypt hash of password at Cost.
func (bcryptHasher) Hash(password string) (string, error) {
	if len(password) > maxPasswordBytes {
		return "", ErrTooLong
	}
	h, err := bcrypt.GenerateFromPassword([]byte(password), Cost)
	if err != nil {
		return "", err
	}
	return string(h), nil
}

// Compare answers nil when password matches hash, ErrMismatch otherwise
// (also for a malformed hash: the caller needs no other distinction).
func (bcryptHasher) Compare(hash, password string) error {
	if bcrypt.CompareHashAndPassword([]byte(hash), []byte(password)) != nil {
		return ErrMismatch
	}
	return nil
}
