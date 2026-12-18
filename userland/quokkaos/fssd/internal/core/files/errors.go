package files

import "errors"

// ErrTooLarge is an upload larger than the free space or the cap.
var ErrTooLarge = errors.New("the file is larger than the space left")
