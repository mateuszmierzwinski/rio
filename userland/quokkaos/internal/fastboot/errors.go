package fastboot

import (
	"errors"
	"fmt"
)

var (
	// ErrAnswer is an answer that is none of OKAY, FAIL, INFO and DATA.
	ErrAnswer = errors.New("fastboot: the device's answer is not one the protocol has")
	// ErrTooLong is a command longer than the protocol carries.
	ErrTooLong = errors.New("fastboot: the command is too long")
	// ErrTooMany is a device that goes on sending INFO lines without end.
	ErrTooMany = errors.New("fastboot: the device sent more lines than the limit")
	// ErrWantsData is an answer that asks for a download, which this client does not make.
	ErrWantsData = errors.New("fastboot: the device asks for data; this client sends none")
)

// FailError is the device's FAIL, with its reason.
type FailError struct {
	Reason string
}

// Error gives the device's reason.
func (e *FailError) Error() string {
	return fmt.Sprintf("fastboot: the device refused: %s", e.Reason)
}
