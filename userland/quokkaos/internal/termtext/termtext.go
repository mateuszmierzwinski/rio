// Package termtext is how text is laid out on a character terminal, for
// the programs that draw on one (nanog, less): how wide each rune is at a
// column, and what is drawn for it. A tab reaches the next stop, a C0
// control character is shown as ^X and a C1 one as <U+009B>, so nothing in
// a file can move the cursor or change the terminal's state.
package termtext

import (
	"fmt"
	"strings"
)

// TabWidth is how many columns a tab stop is apart.
const TabWidth = 8

// c1Width is the columns "<U+0080>" takes.
const c1Width = 8

// isC1 is whether r is a C1 control (U+0080..U+009F). Some terminals act on
// them even in UTF-8 mode: U+009B is CSI, the start of every cursor and
// erase sequence, so it is drawn by name like the rest.
func isC1(r rune) bool { return r >= 0x80 && r <= 0x9f }

// RuneWidth is how many columns r takes at column col: a tab reaches the
// next stop, a C0 control shows as ^X, a C1 one as <U+0080>.
func RuneWidth(r rune, col int) int {
	switch {
	case r == '\t':
		return TabWidth - col%TabWidth
	case r < 0x20 || r == 0x7f:
		return 2
	case isC1(r):
		return c1Width
	}
	return 1
}

// Visible is how a rune is drawn at column col.
func Visible(r rune, col int) string {
	switch {
	case r == '\t':
		return strings.Repeat(" ", RuneWidth(r, col))
	case r == 0x7f:
		return "^?"
	case r < 0x20:
		return "^" + string(r+0x40)
	case isC1(r):
		return fmt.Sprintf("<U+%04X>", r)
	}
	return string(r)
}

// Clip draws line's columns [left, left+width).
func Clip(line []rune, left, width int) string {
	var b strings.Builder
	col := 0
	for _, r := range line {
		w := RuneWidth(r, col)
		if col >= left && col+w <= left+width {
			b.WriteString(Visible(r, col))
		}
		col += w
		if col >= left+width {
			break
		}
	}
	return b.String()
}
