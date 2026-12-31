package main

import "time"

// device is the kernel's /dev/wifi: whole packets read, whole transfers written.
type device interface {
	// Write sends one transfer to the data endpoint or the messages'.
	Write(to byte, transfer []byte) error
	// Read gives the next packet, or errNothingCame after the time.
	Read(within time.Duration) (packet, error)
	Close() error
}
