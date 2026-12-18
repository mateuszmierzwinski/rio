package pager

import (
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/termtext"
)

// The ANSI sequences the pager draws with.
const (
	cursorHome = "\x1b[H"
	clearToEnd = "\x1b[K"
	reverseOn  = "\x1b[7m"
	reverseOff = "\x1b[0m"
	newline    = "\r\n"
)

// lessHelp is the page h shows.
const lessHelp = `                   less (QuokkaOS) -- the keys

  q  Q  :q  ^C           Quit.
  h  H                   This help; q returns.

  j  e  Enter  Down  ^N  Forward one line.
  k  y  Up  ^P  ^K       Back one line.
  Space  f  z  PgDn  ^F  Forward one screen.
  b  w  PgUp  ^B         Back one screen.
  d  ^D                  Forward half a screen.
  u  ^U                  Back half a screen.
  g  <  Home             The first line.
  G  >  End              The last line.

  /pattern               Search forward (a regular expression).
  ?pattern               Search backward.
  n                      Repeat the search.
  N                      Repeat it the other way.

  :n  :p                 The next and the previous file.
  =  ^G                  Which file, and the lines shown.
  r  ^L                  Redraw the screen.

  Started as: less [-N] [-S] [-i] [file...]
    -N line numbers, -S cut long lines instead of wrapping, -i searches ignore case.
`

// moreHelp is what h prints at more's prompt.
const moreHelp = "Space: next page   Enter: next line   d: half a page   /pattern: skip to it   " +
	"=: line number   q: quit"

// draw paints the screen: the text from top, then the status line.
func (v *viewer) draw() {
	var b strings.Builder
	b.WriteString(cursorHome)
	v.drawText(&b)
	b.WriteString(statusBar(v.statusText(), v.cols()))
	_, _ = io.WriteString(v.term, b.String())
}

// drawText writes the text rows: the lines from top, wrapped, then ~ on
// the rows past the end, as less marks them. It records how many lines it
// showed and whether they filled the screen.
func (v *viewer) drawText(b *strings.Builder) {
	rows, used, i := v.textRows(), 0, v.top
	for ; i < v.doc().Lines() && used < rows; i++ {
		for j, row := range v.layout(i) {
			if used == rows {
				break
			}
			b.WriteString(v.gutter(i, j == 0) + row + clearToEnd + newline)
			used++
		}
	}
	v.shown, v.full = i-v.top, used == rows
	for ; used < rows; used++ {
		b.WriteString("~" + clearToEnd + newline)
	}
}

// gutter is the line number before a line's first row (blank before the
// rows it wraps onto), or nothing without -N.
func (v *viewer) gutter(i int, first bool) string {
	switch {
	case !v.opts.LineNumbers:
		return ""
	case first:
		return fmt.Sprintf("%*d ", lineNumberWidth-1, i+1)
	}
	return strings.Repeat(" ", lineNumberWidth)
}

// statusText is the message, or the name and position, with (END) once
// the last line is shown.
func (v *viewer) statusText() string {
	if v.message != "" {
		return v.message
	}
	s := v.doc().Name() + " " + v.position()
	if !v.atEnd() {
		return s
	}
	s += " (END)"
	if v.cur+1 < len(v.docs) {
		s += " - Next: " + v.docs[v.cur+1].Name()
	}
	return s
}

// position is "lines a-b/total n%", the total and the percentage once the
// whole document is read.
func (v *viewer) position() string {
	last := min(v.top+max(v.shown, 1), v.doc().Lines())
	s := fmt.Sprintf("lines %d-%d", min(v.top+1, last), last)
	if v.doc().Done() {
		s += fmt.Sprintf("/%d %d%%", v.doc().Lines(), percent(last, v.doc().Lines()))
	}
	return s
}

func (v *viewer) cols() int {
	_, cols := v.term.Size()
	return cols
}

// statusBar is text in reverse video, cut to the width, the rest of the
// row cleared.
func statusBar(text string, cols int) string {
	return reverseOn + termtext.Clip([]rune(text), 0, max(cols-1, 1)) + reverseOff + clearToEnd
}

// writePrompt redraws the current row as label and answer, the cursor
// after them.
func writePrompt(w io.Writer, label, answer string) {
	_, _ = io.WriteString(w, "\r"+clearToEnd+label+answer)
}

// moveToRow puts the cursor at the start of a screen row (from 1).
func moveToRow(w io.Writer, row int) {
	_, _ = fmt.Fprintf(w, "\x1b[%d;1H", row)
}
