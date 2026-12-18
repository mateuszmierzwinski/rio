package lineedit

import "errors"

// ErrInterrupted is ^C: the line was abandoned.
var ErrInterrupted = errors.New("interrupted")
