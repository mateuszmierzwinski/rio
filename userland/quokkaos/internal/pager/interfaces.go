// Package pager is QuokkaOS's less and more, written here: text from files
// or a pipe shown a screen at a time. less fills the screen, moves both ways
// and searches; more prints into the terminal's scrollback and only goes
// forward, as the classic more does.
//
// The terminal and the text are ports, so every key sequence is testable
// without a terminal, and a pipe is shown while it is still being read.
package pager

// Terminal is the screen the pager draws on and reads keys from, already
// raw.
type Terminal interface {
	// Read returns the bytes typed (as io.Reader).
	Read(p []byte) (int, error)
	// Write draws (as io.Writer).
	Write(p []byte) (int, error)
	// Size is the window's rows and columns.
	Size() (rows, cols int)
}

// Document is the text being paged, as much of it as has been read.
type Document interface {
	// Name is what the status line calls it.
	Name() string
	// Lines is how many lines have been read so far.
	Lines() int
	// Line is line i (from 0), without its line end.
	Line(i int) string
	// Done is whether the whole input has been read.
	Done() bool
	// Changed is signalled after lines arrive and when the input ends. One
	// pending signal stands for any number of changes, so a reader checks
	// Lines and Done before waiting on it.
	Changed() <-chan struct{}
}

// Session pages until the user quits or the input of more runs out.
type Session interface {
	Run() error
}

// keyHandler does what one key asks of less. done ends the pager.
type keyHandler interface {
	Handle(v *viewer, k rune) (done bool)
}

// moreHandler does what one key asks at more's prompt.
type moreHandler interface {
	Handle(m *morePager, d Document) moreNext
}
