package pager

// Options is how less shows the text.
type Options struct {
	// Chop cuts long lines at the screen's edge rather than wrapping them
	// (less -S).
	Chop bool
	// LineNumbers puts each line's number before it (less -N).
	LineNumbers bool
	// IgnoreCase makes searches ignore case (less -i).
	IgnoreCase bool
	// Redraw is signalled when the window changes size; nil when nothing
	// reports that.
	Redraw <-chan struct{}
}

// The keys that are not characters, decoded from their escape sequences into
// Unicode's private use area, where no typed character lands.
const (
	keyUp rune = 0xE000 + iota
	keyDown
	keyPageUp
	keyPageDown
	keyHome
	keyEnd
	keyIgnore
)

// Control characters the pager gives meaning to.
const (
	ctrlC     rune = 0x03
	ctrlG     rune = 0x07
	backspace rune = 0x08
	escape    rune = 0x1b
	del       rune = 0x7f
)

// lineNumberWidth is the columns `-N` takes before each line: seven digits
// and a space, as less prints them.
const lineNumberWidth = 8

// maxLineBytes splits a line longer than this (a binary file, a log written
// without newlines), so one line never holds the whole input.
const maxLineBytes = 64 * 1024

// moreNext is what more does after a key at its prompt.
type moreNext int

const (
	moreAsk    moreNext = iota // stay at the prompt
	moreResume                 // print on
	moreQuit                   // stop
)
