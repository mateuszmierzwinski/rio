package httpd

import "errors"

// The ways a request is refused before it reaches the controller. They are
// named types rather than inline strings because the server maps each one
// to a status, and that mapping is the thing worth testing.
var (
	// ErrLineTooLong is a request line or header longer than MaxLine.
	ErrLineTooLong = errors.New("qmcd: a request line is longer than this server reads")
	// ErrTooManyHeaders is more header lines than MaxHeaders.
	ErrTooManyHeaders = errors.New("qmcd: too many header lines")
	// ErrMalformed is a request line that is not three fields.
	ErrMalformed = errors.New("qmcd: the request line is not a request line")
	// ErrVersion is an HTTP version this server does not speak.
	ErrVersion = errors.New("qmcd: this server speaks HTTP/1.0 and HTTP/1.1")
	// ErrTarget is a target that is not an absolute path, is too long, or
	// carries bytes that are not text.
	ErrTarget = errors.New("qmcd: the request target is not a plain absolute path")
)
