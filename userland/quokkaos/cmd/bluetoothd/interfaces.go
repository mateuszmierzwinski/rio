package main

import "context"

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

// Logger is where the service says what it did.
type Logger interface {
	Printf(format string, args ...any)
}
