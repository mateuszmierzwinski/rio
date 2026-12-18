package store

import "errors"

// The store's errors. None carries a path or an operating-system message:
// they reach the panel's logs, and the panel answers a generic error.
var (
	ErrStateDir = errors.New("store: cannot prepare the state directory")
	ErrRead     = errors.New("store: cannot read the configuration")
	ErrCorrupt  = errors.New("store: the configuration file is not valid JSON")
	ErrWrite    = errors.New("store: cannot write the configuration")
)
