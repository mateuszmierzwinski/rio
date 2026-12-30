// SPDX-License-Identifier: MIT

package installfs

import "errors"

// ErrRecord means a file in the state directory is not the record it is named as.
var ErrRecord = errors.New("installfs: a state record is damaged")
