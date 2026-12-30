package hci

import "errors"

// Sentinel errors of the packet readers and writers.
var (
	// ErrTooLong is a command with more parameters than its length byte can say.
	ErrTooLong = errors.New("hci: more than 255 bytes of parameters")
	// ErrNotAnEvent is a packet that is not an event, or one cut short of what its header says.
	ErrNotAnEvent = errors.New("hci: not a whole event")
	// ErrShort is a reply or a report with fewer bytes than its form needs.
	ErrShort = errors.New("hci: shorter than its form")
)
