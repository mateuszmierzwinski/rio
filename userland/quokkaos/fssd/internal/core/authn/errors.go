package authn

import "errors"

// ErrRandom is a failure of the system's random source at start.
var ErrRandom = errors.New("authn: cannot generate the cache key")
