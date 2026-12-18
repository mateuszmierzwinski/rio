package sftp

import "errors"

// Errors a session ends or refuses a request with.
var (
	ErrBadPacket      = errors.New("sftp: malformed packet")
	ErrPacketTooLarge = errors.New("sftp: packet larger than the limit")
	ErrNoInit         = errors.New("sftp: session did not start with INIT")
	ErrTooManyHandles = errors.New("sftp: too many open handles")
	ErrUnknownHandle  = errors.New("sftp: unknown handle")
	ErrTargetExists   = errors.New("sftp: rename target exists")
	ErrNotADirectory  = errors.New("sftp: not a directory")
	errOpUnsupported  = errors.New("sftp: operation not supported")
)
