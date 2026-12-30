// SPDX-License-Identifier: MIT

package trust

import "errors"

var (
	// ErrUntrustedKey means the release names a key this machine does not hold.
	ErrUntrustedKey = errors.New("trust: the release is signed by a key that is not trusted here")
	// ErrBadSignature means a trusted key did not make this signature over this manifest.
	ErrBadSignature = errors.New("trust: the signature does not match the release")
)
