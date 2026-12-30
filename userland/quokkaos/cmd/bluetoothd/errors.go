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
	// errStillInROM is a controller that reports its ROM's version after its patch was sent.
	errStillInROM = errors.New("the controller still reports its ROM after the patch")
)

// refusedError is a command the controller answered with a status other than success.
type refusedError struct {
	op     hci.Opcode
	status byte
}

func (e refusedError) Error() string {
	return fmt.Sprintf("command %04x: the controller says %02x", uint16(e.op), e.status)
}
