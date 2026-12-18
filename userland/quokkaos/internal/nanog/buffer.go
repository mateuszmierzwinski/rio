package nanog

import "strings"

// newBuffer splits a file's text into lines. A final newline ends the last
// line rather than starting an empty one, as editors and POSIX read it.
func newBuffer(text string) *buffer {
	text = strings.TrimSuffix(text, "\n")
	parts := strings.Split(text, "\n")
	b := &buffer{lines: make([][]rune, len(parts))}
	for i, p := range parts {
		b.lines[i] = []rune(p)
	}
	return b
}

// text is the buffer as a file: lines joined by newlines, with a final one.
func (b *buffer) text() string {
	var s strings.Builder
	for _, l := range b.lines {
		s.WriteString(string(l))
		s.WriteByte('\n')
	}
	return s.String()
}

// insert puts r before p and returns where the cursor goes.
func (b *buffer) insert(p position, r rune) position {
	line := b.lines[p.row]
	line = append(line[:p.col], append([]rune{r}, line[p.col:]...)...)
	b.lines[p.row] = line
	return position{p.row, p.col + 1}
}

// split breaks the line at p (Enter) and returns the new line's start.
func (b *buffer) split(p position) position {
	line := b.lines[p.row]
	head := append([]rune(nil), line[:p.col]...)
	tail := append([]rune(nil), line[p.col:]...)
	b.lines[p.row] = head
	b.lines = append(b.lines[:p.row+1], append([][]rune{tail}, b.lines[p.row+1:]...)...)
	return position{p.row + 1, 0}
}

// backspace removes the rune before p, joining lines at a line's start.
func (b *buffer) backspace(p position) position {
	if p.col > 0 {
		line := b.lines[p.row]
		b.lines[p.row] = append(line[:p.col-1], line[p.col:]...)
		return position{p.row, p.col - 1}
	}
	if p.row == 0 {
		return p
	}
	prev := len(b.lines[p.row-1])
	b.join(p.row - 1)
	return position{p.row - 1, prev}
}

// remove deletes the rune at p, joining the next line at a line's end.
func (b *buffer) remove(p position) {
	line := b.lines[p.row]
	if p.col < len(line) {
		b.lines[p.row] = append(line[:p.col], line[p.col+1:]...)
		return
	}
	if p.row+1 < len(b.lines) {
		b.join(p.row)
	}
}

// join appends line row+1 to line row.
func (b *buffer) join(row int) {
	b.lines[row] = append(b.lines[row], b.lines[row+1]...)
	b.lines = append(b.lines[:row+1], b.lines[row+2:]...)
}

// cutLine removes line row and returns it; the buffer keeps one line.
func (b *buffer) cutLine(row int) []rune {
	line := b.lines[row]
	if len(b.lines) == 1 {
		b.lines[0] = []rune{}
		return line
	}
	b.lines = append(b.lines[:row], b.lines[row+1:]...)
	return line
}

// pasteLines inserts whole lines before row and returns the row after them.
func (b *buffer) pasteLines(row int, lines [][]rune) int {
	copied := make([][]rune, len(lines))
	for i, l := range lines {
		copied[i] = append([]rune(nil), l...)
	}
	b.lines = append(b.lines[:row], append(copied, b.lines[row:]...)...)
	return row + len(lines)
}

// find is the first place at or after from where term occurs, wrapping
// past the end to the start; false when it occurs nowhere.
func (b *buffer) find(term []rune, from position) (position, bool) {
	if len(term) == 0 {
		return from, false
	}
	n := len(b.lines)
	for i := 0; i <= n; i++ {
		row := (from.row + i) % n
		start := 0
		if i == 0 {
			start = from.col
		}
		if col := indexRunes(b.lines[row], term, start); col >= 0 && (i < n || col < from.col) {
			return position{row, col}, true
		}
	}
	return from, false
}
