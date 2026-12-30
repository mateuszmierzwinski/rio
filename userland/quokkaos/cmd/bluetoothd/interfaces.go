package main

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
)

// Transport carries whole HCI packets to and from one controller, each led
// by its kind byte.
type Transport interface {
	Send(packet []byte) error
	// Receive waits for the next packet, until ctx ends: once it has ended
	// the answer is its error, even when packets are waiting.
	Receive(ctx context.Context) ([]byte, error)
}

// Firmware gives a maker's file by its name under the firmware directory.
type Firmware interface {
	Read(name string) ([]byte, error)
}

// CommandSource gives the desktop's commands one at a time; false when none waits.
type CommandSource interface {
	Next() (btstate.Command, bool)
}

// StatusWriter puts the service's status where the desktop reads it, whole or not at all.
type StatusWriter interface {
	Write(text string) error
}

// Logger is where the service says what it did.
type Logger interface {
	Printf(format string, args ...any)
}
