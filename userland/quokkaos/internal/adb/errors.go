package adb

import "errors"

var (
	// ErrMessage is a message whose header does not hold together.
	ErrMessage = errors.New("adb: the device sent a message that is not one")
	// ErrTooLong is a payload larger than was agreed.
	ErrTooLong = errors.New("adb: a payload is larger than agreed")
	// ErrRefused is a device that would not let this computer in.
	ErrRefused = errors.New("adb: the device did not accept this computer; allow USB debugging on its screen")
	// ErrClosed is a stream the device closed before it opened.
	ErrClosed = errors.New("adb: the device refused the command")
	// ErrTooMuch is more output than the limit.
	ErrTooMuch = errors.New("adb: the command's output is larger than the limit")
	// ErrKey is a key file that does not hold an RSA key.
	ErrKey = errors.New("adb: the key file holds no RSA key")
)
