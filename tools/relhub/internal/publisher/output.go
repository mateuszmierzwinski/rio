// SPDX-License-Identifier: MIT

package publisher

import (
	"fmt"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// WriteRelease prints a signed release: the manifest, the key id and the
// signature. Nothing of the private key is in a release, so nothing of it
// can be printed.
func WriteRelease(w io.Writer, release proto.Release) error {
	_, err := fmt.Fprintf(w, "name: %s\nversion: %s\ntarget: %s\nsha256: %s\nsize: %d\nkey_id: %s\nsignature: %s\n",
		release.Name, release.Version, release.Target, release.SHA256, release.Size, release.KeyID, release.Signature)
	return err
}

// WriteKeyPair says where a new key pair is and what to do with each half.
func WriteKeyPair(w io.Writer, pair KeyPair) error {
	_, err := fmt.Fprintf(w, "key id: %s\nprivate key (keep it, mode 0600): %s\npublic key (give it to the hub and to every board): %s\n",
		pair.ID, pair.PrivatePath, pair.PublicPath)
	return err
}
