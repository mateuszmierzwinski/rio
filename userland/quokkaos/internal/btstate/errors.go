package btstate

import "errors"

// ErrNotACommand is a line that is none of the commands, or one with the wrong words after it.
var ErrNotACommand = errors.New("btstate: not a command")
