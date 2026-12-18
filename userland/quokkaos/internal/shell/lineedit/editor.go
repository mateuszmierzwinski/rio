package lineedit

import (
	"bufio"
	"io"
)

// historyMax is how many lines the editor remembers.
const historyMax = 500

// Editor reads lines from a terminal already in raw mode (no ICANON, ECHO
// or ISIG; output still translated LF to CR LF), drawing as it goes.
type Editor struct {
	in       *bufio.Reader
	out      io.Writer
	complete Completer
	columns  func() int // the terminal's width, for listing candidates
	history  []string
}

// keyHandler is what one action does to the line. done ends ReadLine with
// err (nil for a finished line).
type keyHandler interface {
	Handle(e *Editor, st *state, k key) (done bool, err error)
}

// New is an editor reading keys from in and drawing on out.
func New(in io.Reader, out io.Writer, c Completer, columns func() int) *Editor {
	return &Editor{in: bufio.NewReader(in), out: out, complete: c, columns: columns}
}

// ReadLine shows prompt and returns the line typed, without its newline.
// It answers ErrInterrupted for ^C and io.EOF for ^D on an empty line (or
// the end of input).
func (e *Editor) ReadLine(prompt string) (string, error) {
	st := &state{prompt: prompt, history: len(e.history)}
	e.write(prompt)
	for {
		k, err := readKey(e.in)
		if err != nil {
			return "", err
		}
		done, err := handlers[k.action].Handle(e, st, k)
		if k.action != actTab {
			st.tabbed = false
		}
		if done {
			return string(st.line), err
		}
	}
}

// AddHistory remembers a line for the up and down keys: not an empty one,
// not one equal to the last, and no more than historyMax.
func (e *Editor) AddHistory(line string) {
	if line == "" || (len(e.history) > 0 && e.history[len(e.history)-1] == line) {
		return
	}
	e.history = append(e.history, line)
	if len(e.history) > historyMax {
		e.history = e.history[len(e.history)-historyMax:]
	}
}

func (e *Editor) write(s string) { _, _ = io.WriteString(e.out, s) }
