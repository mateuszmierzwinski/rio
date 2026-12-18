// Package nanog is QuokkaOS's text editor, in the manner of GNU nano: the
// file fills the screen, the keys that matter are listed at the bottom, and
// every command is a control key. Written here; it shares no code with nano.
//
// The editor is pure state and drawing. The terminal and the files are
// ports, so every key sequence is testable without either.
package nanog

// Terminal is the screen nanog draws on and reads keys from, already raw.
type Terminal interface {
	// Read returns the bytes typed (as io.Reader).
	Read(p []byte) (int, error)
	// Write draws (as io.Writer).
	Write(p []byte) (int, error)
	// Size is the window's rows and columns.
	Size() (rows, cols int)
}

// Files reads and writes whole files.
type Files interface {
	// Read returns a file's bytes; a missing file is an error satisfying
	// errors.Is(err, fs.ErrNotExist), which nanog takes as a new file.
	Read(path string) ([]byte, error)
	// Write replaces a file's bytes, keeping its permissions (0644 when new).
	Write(path string, data []byte) error
}

// Session is an editing session: Run edits until the user exits.
type Session interface {
	Run() error
}

// keyHandler does what one key asks in the text. done ends the editor.
type keyHandler interface {
	Handle(e *Editor, k key) (done bool)
}
