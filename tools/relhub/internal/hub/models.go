// SPDX-License-Identifier: MIT

package hub

import "mattmierzwinski.com/rio/tools/relhub/internal/manifest"

// Submission is a release as a publisher presents it, before any of it is
// believed.
type Submission struct {
	Manifest    manifest.Manifest
	Description string
	Signature   []byte
	KeyID       string
}

// DefaultMaxArtifact is the largest artifact the hub accepts unless told otherwise.
const DefaultMaxArtifact = 64 << 20 // 64 MiB
