// SPDX-License-Identifier: MIT

// Package trust decides whether a release was signed by a publisher this
// machine trusts. The hub and the board ask the same question with the same
// code; they differ only in whose keys the ring holds.
package trust

import "crypto/ed25519"

// Ring is the set of publisher public keys a machine trusts, found by key id.
type Ring interface {
	// Lookup returns the trusted key with that id, if there is one.
	Lookup(id string) (ed25519.PublicKey, bool)
	// Len is how many keys the ring holds.
	Len() int
}
