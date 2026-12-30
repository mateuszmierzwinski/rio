// SPDX-License-Identifier: MIT

package localfiles

import "errors"

var (
	// ErrSecretMode means a secret file others can read is refused, as ssh does.
	ErrSecretMode = errors.New("localfiles: a secret file must not be readable by group or others (chmod 600)")
	// ErrSecretSize means a secret file is not this large.
	ErrSecretSize = errors.New("localfiles: the file is too large to be a key or a token")
	// ErrKeyExists means a key pair is never written over another.
	ErrKeyExists = errors.New("localfiles: a key with this id is already in that directory")
)
