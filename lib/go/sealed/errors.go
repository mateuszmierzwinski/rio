package sealed

import "errors"

var (
	// ErrKeyLength is a key that is not 32 bytes (AES-256).
	ErrKeyLength = errors.New("sealed: key must be 32 bytes (AES-256)")
	// ErrMalformed is a token that is too short, tampered with, or sealed
	// under other associated data.
	ErrMalformed = errors.New("sealed: malformed or tampered ciphertext")
)
