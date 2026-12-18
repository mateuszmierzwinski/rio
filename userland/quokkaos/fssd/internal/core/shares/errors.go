package shares

import "errors"

// ErrNoShare is the answer when there is no such share for this caller over
// this protocol.
var ErrNoShare = errors.New("no such share")
