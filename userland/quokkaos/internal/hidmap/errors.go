package hidmap

import "errors"

// What a report map that cannot be used is refused with.
var (
	ErrMalformed = errors.New("hidmap: the report map is cut short or put together wrongly")
	ErrNoMouse   = errors.New("hidmap: the report map describes no mouse")
)
