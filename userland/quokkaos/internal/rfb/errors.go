package rfb

import "errors"

var (
	// ErrVersion is a client that does not speak RFB 3.x.
	ErrVersion = errors.New("rfb: unsupported protocol version")
	// ErrSecurityType is a client choosing a security type not offered.
	ErrSecurityType = errors.New("rfb: security type not offered")
	// ErrAuthFailed is a wrong password.
	ErrAuthFailed = errors.New("rfb: authentication failed")
	// ErrLockedOut is an address with too many recent failures.
	ErrLockedOut = errors.New("rfb: too many failed authentications")
	// ErrPixelFormat is a SetPixelFormat the server cannot produce.
	ErrPixelFormat = errors.New("rfb: unsupported pixel format")
	// ErrTooLarge is a client message past the server's limits.
	ErrTooLarge = errors.New("rfb: message too large")
	// ErrMessageType is a client message the protocol does not define.
	ErrMessageType = errors.New("rfb: unknown message type")
	// ErrBusy is a connection past MaxSessions.
	ErrBusy = errors.New("rfb: too many sessions")
)
