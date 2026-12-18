package nanog

import (
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/termtext"
)

// Version is what the title bar names.
const Version = "nanog 1.0"

// The ANSI sequences nanog draws with.
const (
	inverse   = "\x1b[7m"
	plain     = "\x1b[0m"
	clearLine = "\x1b[K"
	clearAll  = "\x1b[H\x1b[2J"
)

// shortcuts are the two help lines at the bottom: key, then what it does.
var shortcuts = [2][]string{
	{"^G", "Help", "^O", "Write Out", "^W", "Where Is", "^K", "Cut", "^C", "Location"},
	{"^X", "Exit", "^Y", "Prev Page", "^V", "Next Page", "^U", "Paste", "^A", "Line Start"},
}

// draw repaints the screen: the title, the text, the status line (the
// prompt p when one is open) and the shortcuts, then places the cursor.
func (e *Editor) draw(p *prompt) {
	rows, cols := e.term.Size()
	e.scroll(cols)
	var b strings.Builder
	moveTo(&b, 1, 1)
	b.WriteString(inverse + titleBar(e.title(), e.modified, cols) + plain)
	for i := 0; i < e.textRows(); i++ {
		moveTo(&b, 2+i, 1)
		if row := e.top + i; row < len(e.buf.lines) {
			b.WriteString(termtext.Clip(e.buf.lines[row], e.left, cols))
		}
		b.WriteString(clearLine)
	}
	moveTo(&b, rows-2, 1)
	b.WriteString(statusLine(p, e.message, cols) + clearLine)
	for i, line := range shortcuts {
		moveTo(&b, rows-1+i, 1)
		b.WriteString(shortcutLine(line, cols) + clearLine)
	}
	e.placeCursor(&b, p, rows)
	_, _ = e.term.Write([]byte(b.String()))
}

// scroll keeps the cursor on the screen, vertically and horizontally.
func (e *Editor) scroll(cols int) {
	if e.cur.row < e.top {
		e.top = e.cur.row
	}
	if e.cur.row >= e.top+e.textRows() {
		e.top = e.cur.row - e.textRows() + 1
	}
	col := screenCol(e.buf.lines[e.cur.row], e.cur.col)
	if col < e.left {
		e.left = col
	}
	if col >= e.left+cols-1 {
		e.left = col - cols + 2
	}
}

// placeCursor puts the cursor in the text, or after a prompt's answer.
func (e *Editor) placeCursor(b *strings.Builder, p *prompt, rows int) {
	if p != nil {
		moveTo(b, rows-2, len([]rune(p.label))+len(p.answer)+1)
		return
	}
	col := screenCol(e.buf.lines[e.cur.row], e.cur.col)
	moveTo(b, 2+e.cur.row-e.top, col-e.left+1)
}

func (e *Editor) title() string {
	if e.path == "" {
		return "New Buffer"
	}
	return e.path
}

// showHelp fills the screen with the key list.
func (e *Editor) showHelp() {
	text := clearAll + inverse + " " + Version + " help " + plain + "\r\n\r\n" + strings.Join(helpLines, "\r\n") +
		"\r\n\r\n(any key returns to the text)"
	_, _ = e.term.Write([]byte(text))
}

// helpLines describe every key nanog answers.
var helpLines = []string{
	"^O  write the file (Enter accepts the name)    ^X  exit, asking to save changes",
	"^K  cut the line (repeat to cut more)          ^U  paste what was cut",
	"^W  search forward, wrapping                   ^C  where the cursor is",
	"^Y  previous page    ^V  next page             ^A / ^E  start / end of line",
	"Arrows, Home, End, PgUp, PgDn, Delete and Backspace work as usual.",
	"At a prompt: Enter accepts, ^C cancels.",
}

// moveTo writes the escape that puts the cursor at row, col (1-based).
func moveTo(b *strings.Builder, row, col int) {
	fmt.Fprintf(b, "\x1b[%d;%dH", row, max(1, col))
}

// titleBar is the version on the left, the name in the middle and
// "Modified" on the right, cols wide.
func titleBar(name string, modified bool, cols int) string {
	right := ""
	if modified {
		right = "Modified  "
	}
	left := "  " + Version
	bar := []rune(strings.Repeat(" ", max(cols, 1)))
	put(bar, 0, left)
	put(bar, max(len(left)+1, (cols-len([]rune(name)))/2), name)
	put(bar, cols-len(right), right)
	return string(bar)
}

// put writes s into bar at column at, as much as fits.
func put(bar []rune, at int, s string) {
	for i, r := range []rune(s) {
		if at+i >= 0 && at+i < len(bar) {
			bar[at+i] = r
		}
	}
}

// statusLine is the open prompt, or the message in brackets, centred.
func statusLine(p *prompt, message string, cols int) string {
	if p != nil {
		return inverse + p.label + string(p.answer) + plain
	}
	if message == "" {
		return ""
	}
	text := "[ " + message + " ]"
	pad := max(0, (cols-len([]rune(text)))/2)
	return strings.Repeat(" ", pad) + inverse + text + plain
}

// shortcutLine lays key/description pairs out in equal columns.
func shortcutLine(pairs []string, cols int) string {
	cell := max(8, cols/(len(pairs)/2))
	var b strings.Builder
	for i := 0; i+1 < len(pairs); i += 2 {
		text := " " + pairs[i+1]
		width := min(cell-len(pairs[i]), len(text))
		b.WriteString(inverse + pairs[i] + plain + text[:max(0, width)])
		b.WriteString(strings.Repeat(" ", max(0, cell-len(pairs[i])-width)))
	}
	return b.String()
}
