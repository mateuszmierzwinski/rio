package ptp

import (
	"errors"
	"fmt"
)

// Sentinel errors of the package.
var (
	// ErrShort is a container or a dataset that ends before what it says it holds.
	ErrShort = errors.New("ptp: the device's answer is cut short")
	// ErrMalformed is a container that is not what the moment calls for.
	ErrMalformed = errors.New("ptp: the device's answer is not a container of the kind expected")
	// ErrTooMany is an answer that names more than this program will hold.
	ErrTooMany = errors.New("ptp: the device's answer is larger than the limit")
	// ErrNotFound is a path that names nothing on the device.
	ErrNotFound = errors.New("ptp: no such file or folder on the device")
	// ErrLocked is a phone that has to be unlocked, or told to allow the transfer, before it answers.
	ErrLocked = errors.New("ptp: the device gives no storage; unlock it and allow file transfer on its screen")
)

// ResponseError is a response code other than OK.
type ResponseError struct {
	Operation uint16
	Code      uint16
}

// Error says which operation the device refused and with what code.
func (e *ResponseError) Error() string {
	return fmt.Sprintf("ptp: the device answered operation %#04x with %#04x (%s)", e.Operation, e.Code, responseName(e.Code))
}

// alreadyOpen says whether err is the device's "session already open".
func alreadyOpen(err error) bool {
	var refused *ResponseError
	return errors.As(err, &refused) && refused.Code == respSessionAlreadyOpen
}
