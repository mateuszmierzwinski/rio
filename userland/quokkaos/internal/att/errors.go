package att

import "errors"

// ErrMalformed is an answer that is not the unit it should be, or whose own
// lengths do not fit what arrived.
var ErrMalformed = errors.New("att: an answer that does not hold together")
