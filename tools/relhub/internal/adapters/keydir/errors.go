// SPDX-License-Identifier: MIT

package keydir

import "errors"

// ErrKeyFile means a *.pub file in the directory is not a public key. The start
// is refused rather than the file skipped: a machine that silently trusts
// fewer keys than its operator installed is a puzzle nobody needs.
var ErrKeyFile = errors.New("keydir: a .pub file is not a public key")
