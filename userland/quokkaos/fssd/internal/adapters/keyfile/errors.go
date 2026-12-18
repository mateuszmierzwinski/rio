package keyfile

import "errors"

// ErrKey is a key file that cannot be read, made or parsed. It names no path.
var ErrKey = errors.New("keyfile: cannot load the sealing key")
