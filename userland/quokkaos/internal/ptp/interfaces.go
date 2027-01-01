package ptp

import "io"

// Transport moves bytes to and from the device's bulk endpoints. One Send
// or Take is one USB transfer.
type Transport interface {
	// Send sends the bytes as one transfer.
	Send(data []byte) error
	// Take takes one transfer of at most max bytes; it may be empty.
	Take(max int) ([]byte, error)
}

// Device is a camera or a phone spoken to in PTP or MTP.
type Device interface {
	// Open starts the session and reads who the device is.
	Open() (DeviceInfo, error)
	// Close ends the session.
	Close() error
	// Storages lists the device's storages.
	Storages() ([]Storage, error)
	// Children lists what lies in a folder of a storage (RootFolder: its top).
	Children(storage, folder uint32) ([]Object, error)
	// Fetch writes an object's contents to w and says how many bytes went.
	Fetch(handle uint32, w io.Writer) (int64, error)
}
