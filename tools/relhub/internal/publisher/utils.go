// SPDX-License-Identifier: MIT

package publisher

import (
	"crypto/sha256"
	"encoding/hex"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

// Describe measures an artifact and makes the manifest of the release the
// request names; a request outside the grammar is refused here, before
// anything is signed.
func Describe(request Request, artifact io.Reader) (manifest.Manifest, error) {
	digest := sha256.New()
	size, err := io.Copy(digest, artifact)
	if err != nil {
		return manifest.Manifest{}, err
	}
	described := manifest.Manifest{
		Name:    request.Name,
		Version: request.Version,
		Target:  request.Target,
		SHA256:  hex.EncodeToString(digest.Sum(nil)),
		Size:    size,
	}
	return described, manifest.Validate(described)
}
