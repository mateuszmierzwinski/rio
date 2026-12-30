// SPDX-License-Identifier: MIT

package trust

import "mattmierzwinski.com/rio/tools/relhub/internal/manifest"

// Check accepts a release only when the key it names is in the ring and that
// key's signature over the manifest's canonical bytes is the one presented.
// The key id is a hint for finding the key and nothing more: the key that
// verifies is always one this machine already held.
func Check(ring Ring, m manifest.Manifest, keyID string, signature []byte) error {
	public, ok := ring.Lookup(keyID)
	if !ok {
		return ErrUntrustedKey
	}
	if !manifest.Verify(public, m, signature) {
		return ErrBadSignature
	}
	return nil
}
