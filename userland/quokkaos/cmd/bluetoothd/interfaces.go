package main

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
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

// BondStore keeps paired devices' keys, by address.
type BondStore interface {
	Save(address hci.Address, bond smp.Bond) error
	Has(address hci.Address) bool
	Load(address hci.Address) (smp.Bond, bool)
}

// Pointer is the desktop's pointer as a mouse moves it.
type Pointer interface {
	Motion(dx, dy int, buttons uint8, wheel int)
}

// Random gives sixteen fresh random bytes, for one pairing.
type Random interface {
	Key() (smp.Key, error)
}

// StatusWriter puts the service's status where the desktop reads it, whole or not at all.
type StatusWriter interface {
	Write(text string) error
}

// Logger is where the service says what it did.
type Logger interface {
	Printf(format string, args ...any)
}
