// SPDX-License-Identifier: MIT

package keys

import "errors"

// Neither error quotes what was read: it may be a private key.
var (
	ErrKeyFormat       = errors.New("keys: not a key file (one line of base64 was expected)")
	ErrSignatureFormat = errors.New("keys: not a signature (base64 of 64 bytes was expected)")
)
