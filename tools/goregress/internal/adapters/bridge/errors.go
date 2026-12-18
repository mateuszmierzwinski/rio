package bridge

import "errors"

// ErrRelay is an answer from the bridge that is not the expected `OK`.
var ErrRelay = errors.New("bridge: the relay did not acknowledge")
