// SPDX-License-Identifier: MIT

package api

import (
	"crypto/sha256"
	"crypto/subtle"
)

// minToken is the shortest publish token accepted.
const minToken = 16

// tokenGate holds the SHA-256 of the publish token, never the token: what
// stays in memory for the hub's lifetime cannot be replayed as a credential
// (Rule 22.1). The fields are set once and only read.
type tokenGate struct {
	digest  [sha256.Size]byte
	enabled bool
}

// NewTokenGate is the gate for a token; an empty token is a hub nobody can
// publish to. The caller zeroes the token once this returns.
func NewTokenGate(token []byte) (Gate, error) {
	if len(token) == 0 {
		return &tokenGate{}, nil
	}
	if len(token) < minToken {
		return nil, ErrWeakToken
	}
	return &tokenGate{digest: sha256.Sum256(token), enabled: true}, nil
}

// Enabled implements Gate.
func (g *tokenGate) Enabled() bool { return g.enabled }

// Allows implements Gate. Both sides are hashed first, so the comparison is
// of equal lengths and in constant time whatever was presented.
func (g *tokenGate) Allows(presented string) bool {
	sum := sha256.Sum256([]byte(presented))
	return g.enabled && subtle.ConstantTimeCompare(sum[:], g.digest[:]) == 1
}
