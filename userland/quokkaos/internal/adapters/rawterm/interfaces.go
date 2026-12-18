// Package rawterm is the terminal a full-screen program runs on (nanog,
// less, more): put into raw mode so every key reaches the program as typed,
// optionally switched to the alternate screen, and given back as it was
// found by Restore.
package rawterm

// Terminal is an open raw terminal.
type Terminal interface {
	// Read returns the bytes typed (as io.Reader).
	Read(p []byte) (int, error)
	// Write draws (as io.Writer).
	Write(p []byte) (int, error)
	// Size is the window's rows and columns, 24x80 when it cannot be read.
	Size() (rows, cols int)
	// Restore gives the terminal back as Open found it; safe to call twice.
	Restore()
}
