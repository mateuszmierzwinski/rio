package btbond

import "errors"

// ErrNotABond is text that is not a bond file, whole and well formed.
var ErrNotABond = errors.New("btbond: not a bond file")
