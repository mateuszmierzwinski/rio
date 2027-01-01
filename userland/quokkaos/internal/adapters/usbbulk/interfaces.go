package usbbulk

// Link is one device's pair of bulk endpoints, and its control endpoint.
type Link interface {
	// Send sends data as one transfer.
	Send(data []byte) error
	// Take takes one transfer of at most max bytes.
	Take(max int) ([]byte, error)
	// Control makes a control request; for an IN request it answers `length` bytes of data.
	Control(kind, request uint8, value, index, length uint16, data []byte) ([]byte, error)
	// ClearHalts clears a halt on both bulk endpoints, after a stall.
	ClearHalts() error
}
