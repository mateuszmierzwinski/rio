package reserved

import "errors"

// ErrNotDir is a reserved directory that is not a plain directory.
var ErrNotDir = errors.New("reserved: not a plain directory")
