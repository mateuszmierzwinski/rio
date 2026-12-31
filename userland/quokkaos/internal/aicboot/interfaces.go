package aicboot

import "time"

// Link carries whole USB transfers to and from the chip.
type Link interface {
	// Send sends one transfer.
	Send(transfer []byte) error
	// Receive gives the next transfer from the chip, or an error when none
	// comes within the time.
	Receive(within time.Duration) ([]byte, error)
}

// FileReader gives one of the maker's files by its name, whole.
type FileReader interface {
	ReadFirmware(name string) ([]byte, error)
}

// Sleeper waits; a test's does not.
type Sleeper interface {
	Sleep(d time.Duration)
}

// Uploader readies a chip that waits for its firmware.
type Uploader interface {
	// Identify reads which chip this is.
	Identify() (Silicon, error)
	// Upload sets the chip up, loads the maker's files and starts the
	// firmware. The chip then leaves the bus and comes back as another device.
	Upload(s Silicon) error
}
