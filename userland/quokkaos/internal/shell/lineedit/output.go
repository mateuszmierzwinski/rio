package lineedit

import (
	"fmt"
	"strings"
)

// The ANSI sequences the editor draws with.
const (
	clearScreen = "\x1b[H\x1b[2J"
	clearToEnd  = "\x1b[K"
)

// redraw rewrites the prompt's last line and the line being edited, then
// puts the cursor back where it is in the line.
func (e *Editor) redraw(st *state) {
	var b strings.Builder
	b.WriteString("\r" + lastLine(st.prompt) + string(st.line) + clearToEnd)
	if back := len(st.line) - st.cursor; back > 0 {
		fmt.Fprintf(&b, "\x1b[%dD", back)
	}
	e.write(b.String())
}

// listing lays candidates out in columns across width, each shown by its
// last path element (a directory keeps its slash).
func listing(cands []string, width int) string {
	names := make([]string, len(cands))
	longest := 0
	for i, c := range cands {
		names[i] = displayName(c)
		longest = max(longest, len([]rune(names[i])))
	}
	cell := longest + 2
	perRow := max(1, width/cell)
	var b strings.Builder
	for i, n := range names {
		b.WriteString(n)
		if (i+1)%perRow == 0 || i == len(names)-1 {
			b.WriteString("\n")
		} else {
			b.WriteString(strings.Repeat(" ", cell-len([]rune(n))))
		}
	}
	return b.String()
}
