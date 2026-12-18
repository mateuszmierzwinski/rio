package pager

import (
	"io"
	"unicode"
)

// askLine reads an answer typed after label on the current screen line:
// Enter takes it; ^C, ^G, ESC, or backspacing past its start abandons it
// (ok false). It redraws the line after every key.
func askLine(keys <-chan rune, w io.Writer, label string) (string, bool) {
	var answer []rune
	for {
		writePrompt(w, label, string(answer))
		k, open := <-keys
		switch {
		case !open || k == ctrlC || k == ctrlG || k == escape:
			return "", false
		case k == '\r' || k == '\n':
			return string(answer), true
		case k == backspace || k == del:
			if len(answer) == 0 {
				return "", false
			}
			answer = answer[:len(answer)-1]
		case unicode.IsPrint(k) && k < keyUp:
			answer = append(answer, k)
		}
	}
}

// ask reads an answer on less's status line.
func (v *viewer) ask(label string) (string, bool) {
	moveToRow(v.term, v.textRows()+1)
	return askLine(v.keys, v.term, label)
}
