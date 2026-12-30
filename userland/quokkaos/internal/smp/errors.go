package smp

import (
	"errors"
	"fmt"
)

var (
	// ErrOutOfOrder is a unit that does not belong where the exchange stands, or is malformed.
	ErrOutOfOrder = errors.New("smp: a unit out of its place")
	// ErrConfirm is a device whose random number does not give the confirm it sent first.
	ErrConfirm = errors.New("smp: the other device's confirm value does not match")
	// ErrKeySize is a device that offers a key shorter than is taken.
	ErrKeySize = errors.New("smp: the offered key is too short")
)

// FailedError is a pairing the other device ended, with its reason.
type FailedError struct{ Reason byte }

func (e FailedError) Error() string {
	return fmt.Sprintf("smp: the other device ended the pairing, reason %02x", e.Reason)
}
