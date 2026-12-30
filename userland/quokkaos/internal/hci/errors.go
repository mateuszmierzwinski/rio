package hci

import "errors"

// Sentinel errors of the packet readers and writers.
var (
	// ErrTooLong is a command with more parameters than its length byte can say, or data longer than a packet carries.
	ErrTooLong = errors.New("hci: more than a packet carries")
	// ErrNotData is a packet that is not data, or one cut short of what its header says.
	ErrNotData = errors.New("hci: not a whole data packet")
	// ErrNotAnEvent is a packet that is not an event, or one cut short of what its header says.
	ErrNotAnEvent = errors.New("hci: not a whole event")
	// ErrNotAnAddress is text that is not six pairs of hex digits with colons between.
	ErrNotAnAddress = errors.New("hci: not an address")
	// ErrShort is a reply or a report with fewer bytes than its form needs.
	ErrShort = errors.New("hci: shorter than its form")
)
