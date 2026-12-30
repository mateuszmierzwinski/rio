// SPDX-License-Identifier: MIT

package manifest

import "errors"

// The refusals of a manifest, one per field, and of the bytes that do not
// match one. None of them quotes the offending value: it is attacker-chosen.
var (
	ErrName           = errors.New("manifest: the name must match [a-z0-9][a-z0-9-]{0,63}")
	ErrVersion        = errors.New("manifest: the version must be MAJOR.MINOR.BUILD in digits")
	ErrTarget         = errors.New("manifest: the target must match [a-z0-9][a-z0-9_]{0,31}")
	ErrDigest         = errors.New("manifest: the sha256 must be 64 lower-case hex digits")
	ErrSize           = errors.New("manifest: the size must not be negative")
	ErrSizeMismatch   = errors.New("manifest: the artifact's size is not the signed size")
	ErrDigestMismatch = errors.New("manifest: the artifact's sha256 is not the signed sha256")
)
