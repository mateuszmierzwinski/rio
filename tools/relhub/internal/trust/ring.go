// SPDX-License-Identifier: MIT

package trust

import (
	"crypto/ed25519"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
)

// ring is a fixed set of keys by id. It is built once and only read after,
// so it needs no lock.
type ring struct {
	byID map[string]ed25519.PublicKey
}

// NewRing is a ring of exactly these keys. The id of each is computed here,
// from the key itself: nothing else's word for it is taken.
func NewRing(publics ...ed25519.PublicKey) Ring {
	byID := make(map[string]ed25519.PublicKey, len(publics))
	for _, public := range publics {
		byID[keys.ID(public)] = public
	}
	return &ring{byID: byID}
}

// Lookup implements Ring.
func (r *ring) Lookup(id string) (ed25519.PublicKey, bool) {
	public, ok := r.byID[id]
	return public, ok
}

// Len implements Ring.
func (r *ring) Len() int { return len(r.byID) }
