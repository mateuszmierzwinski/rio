package shell

import (
	"fmt"
	"io"
)

// clearScreen homes the cursor and clears the screen and the scrollback
// (ESC [ 3 J, which xterm, iTerm and Terminus honour; a terminal without it
// still clears the screen).
const clearScreen = "\x1b[H\x1b[2J\x1b[3J"

// writeClearScreen is what clear prints.
func writeClearScreen(out io.Writer) {
	_, _ = io.WriteString(out, clearScreen)
}

// writeTextHeader is the line head and tail print before each file when
// there are several, with a blank line between files, as GNU's do:
// "==> name <==" ("standard input" for -).
func writeTextHeader(out io.Writer, name string, first bool) {
	if name == "-" {
		name = "standard input"
	}
	if !first {
		_, _ = io.WriteString(out, "\n")
	}
	_, _ = fmt.Fprintf(out, "==> %s <==\n", name)
}
