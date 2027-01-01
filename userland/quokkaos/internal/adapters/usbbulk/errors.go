package usbbulk

import (
	"errors"
	"fmt"
)

// Sentinel errors of the package.
var (
	// ErrAnswer is an answer from the kernel that is not the one the request calls for.
	ErrAnswer = errors.New("usbbulk: the kernel's answer does not fit the request")
	// ErrTooLong is more data than one transfer carries.
	ErrTooLong = errors.New("usbbulk: more than one transfer carries")
)

// Errnos the kernel answers a transfer with.
const (
	errnoStalled = 32
	errnoSilent  = 110
)

// TransferError is a transfer or a request the device or the kernel refused.
type TransferError struct {
	Errno int
}

// Error names the refusals a person can do something about.
func (e *TransferError) Error() string {
	switch e.Errno {
	case errnoStalled:
		return "usbbulk: the device refused the transfer (stall)"
	case errnoSilent:
		return "usbbulk: the device did not answer"
	default:
		return fmt.Sprintf("usbbulk: the transfer failed (errno %d)", e.Errno)
	}
}

// Stalled says whether the endpoint halted: the caller may clear it and go on.
func (e *TransferError) Stalled() bool { return e.Errno == errnoStalled }

// Silent says whether the device simply did not answer in the kernel's time: a wait may be tried again.
func (e *TransferError) Silent() bool { return e.Errno == errnoSilent }
