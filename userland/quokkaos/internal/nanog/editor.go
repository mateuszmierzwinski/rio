package nanog

import (
	"bufio"
	"errors"
	"io/fs"
)

// Editor is one nanog session on one file.
type Editor struct {
	term     Terminal
	files    Files
	in       *bufio.Reader
	buf      *buffer
	path     string
	cur      position
	top      int // first line on the screen
	left     int // first column on the screen
	want     int // the column up and down try to keep
	modified bool
	message  string
	cut      [][]rune // what ^K took; ^U puts it back
	cutting  bool     // the last key was ^K, so the next one adds to cut
	search   []rune
	quit     bool
}

// New is an editing session on path (which may not exist yet: a new file).
func New(term Terminal, files Files, path string) (Session, error) {
	return newEditor(term, files, path)
}

// newEditor is New with the concrete editor, for the tests.
func newEditor(term Terminal, files Files, path string) (*Editor, error) {
	e := &Editor{term: term, files: files, in: bufio.NewReader(term), path: path, buf: newBuffer("")}
	if path == "" {
		e.message = "New buffer"
		return e, nil
	}
	data, err := files.Read(path)
	switch {
	case errors.Is(err, fs.ErrNotExist):
		e.message = "New file"
	case err != nil:
		return nil, err
	default:
		e.buf = newBuffer(string(data))
		e.message = "Read " + itoa(len(e.buf.lines)) + " lines"
	}
	return e, nil
}

// Run edits until ^X (or the end of input) and returns nil, or the error
// that ended input.
func (e *Editor) Run() error {
	for !e.quit {
		e.draw(nil)
		k, err := readKey(e.in)
		if err != nil {
			return nil
		}
		wasCutting := k.action == actCut
		e.message = ""
		editHandlers[k.action].Handle(e, k)
		e.cutting = wasCutting
	}
	return nil
}

// moveTo puts the cursor at p, kept inside the text, and remembers the
// column for up and down.
func (e *Editor) moveTo(p position) {
	e.cur = e.clamp(p)
	e.want = screenCol(e.buf.lines[e.cur.row], e.cur.col)
}

// moveRow goes to another line at the column remembered.
func (e *Editor) moveRow(row int) {
	row = max(0, min(row, len(e.buf.lines)-1))
	line := e.buf.lines[row]
	col := 0
	for col < len(line) && screenCol(line, col+1) <= e.want {
		col++
	}
	e.cur = position{row, col}
}

func (e *Editor) clamp(p position) position {
	p.row = max(0, min(p.row, len(e.buf.lines)-1))
	p.col = max(0, min(p.col, len(e.buf.lines[p.row])))
	return p
}

// textRows is how many lines of text fit on the screen.
func (e *Editor) textRows() int {
	rows, _ := e.term.Size()
	return max(1, rows-4)
}

// changed marks the buffer modified and puts the cursor at p.
func (e *Editor) changed(p position) {
	e.modified = true
	e.moveTo(p)
}
