package main

import (
	"errors"
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

var (
	// errNoAnswer is a command the controller did not answer in time.
	errNoAnswer = errors.New("the controller did not answer")
	// errOutsideDirectory is a firmware name that would leave the firmware directory.
	errOutsideDirectory = errors.New("a firmware name must stay inside the firmware directory")
	// errListenRange is a -listen outside what is allowed.
	errListenRange = errors.New("-listen is between 0 and one minute")
	// errOneTask is a command line that asks for two things at once.
	errOneTask = errors.New("-listen and -services are one or the other")
	// errCommandTooLong is a command file longer than any command.
	errCommandTooLong = errors.New("a command file longer than a command")
	// errNotEncrypted is a link the controller reports as not encrypted after it was asked to be.
	errNotEncrypted = errors.New("the link was not encrypted")
	// errNoBondStore is a service asked to pair that was given nowhere to keep keys or no random source.
	errNoBondStore = errors.New("this service cannot pair: it has no place for keys")
	// errNoMouse is a device without a human-interface service this stack can use (a boot-protocol mouse report with notices).
	errNoMouse = errors.New("the device offers no mouse this stack can use yet")
	// errNoPointer is a service with no desktop pointer to move.
	errNoPointer = errors.New("there is no desktop pointer to move")
	// errNotHeard is a device the desktop names that the service has not heard.
	errNotHeard = errors.New("that device is not in range")
	// errDisconnected is a connection that ended while an answer was waited for.
	errDisconnected = errors.New("the connection ended")
	// errTooManyPieces is a frame that would need more packets than the controller holds at once.
	errTooManyPieces = errors.New("a frame of more pieces than the controller holds")
	// errEndlessList is a device whose list of services never ends.
	errEndlessList = errors.New("the device's list of services does not end")
	// errStillInROM is a controller that reports its ROM's version after its patch was sent.
	errStillInROM = errors.New("the controller still reports its ROM after the patch")
)

// refusedError is a command the controller answered with a status other than success.
type refusedError struct {
	op     hci.Opcode
	status byte
}

// notConnectedError is a connection the controller reports as not made.
type notConnectedError struct{ status byte }

func (e notConnectedError) Error() string {
	return fmt.Sprintf("the connection was not made: the controller says %02x", e.status)
}

func (e refusedError) Error() string {
	return fmt.Sprintf("command %04x: the controller says %02x", uint16(e.op), e.status)
}
