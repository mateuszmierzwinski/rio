package adb

import "io"

// Transport moves bytes to and from the debugger's bulk endpoints.
type Transport interface {
	Send(data []byte) error
	Take(max int) ([]byte, error)
}

// Signer proves who this computer is. The key stays with the signer: it
// is read for each use and kept nowhere (Rule 22).
type Signer interface {
	// Sign signs the device's token.
	Sign(token []byte) ([]byte, error)
	// PublicKey gives the key in the form a device stores.
	PublicKey() ([]byte, error)
}

// Client speaks to a device's debugger.
type Client interface {
	// Connect makes the connection and gives what the device says of itself.
	Connect() (string, error)
	// Shell runs a command on the device and writes its output to w.
	Shell(command string, w io.Writer) error
}

// silent is an error that says a wait simply ran out.
type silent interface {
	Silent() bool
}
