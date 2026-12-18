package lineedit

import "strings"

// tabKey completes the word before the cursor: one candidate is put in
// whole (with a space, or nothing after a directory's slash); several are
// narrowed to their common prefix, and a second TAB lists them.
type tabKey struct{}

func (tabKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	if e.complete == nil {
		return false, nil
	}
	start, cands := e.complete.Complete(st.line, st.cursor)
	word := string(st.line[start:st.cursor])
	switch {
	case len(cands) == 0:
		e.write("\a")
	case len(cands) == 1:
		e.insertCompletion(st, start, cands[0]+suffixFor(cands[0]))
	default:
		e.narrow(st, start, word, cands)
	}
	st.tabbed = true
	return false, nil
}

// narrow puts in what every candidate shares, or lists them when that
// adds nothing and TAB was pressed twice.
func (e *Editor) narrow(st *state, start int, word string, cands []string) {
	prefix := commonPrefix(cands)
	if len(prefix) > len(word) {
		e.insertCompletion(st, start, prefix)
		return
	}
	if st.tabbed {
		e.write("\n" + listing(cands, e.width()) + st.prompt)
		e.redraw(st)
		return
	}
	e.write("\a")
}

// insertCompletion replaces the word being completed with text.
func (e *Editor) insertCompletion(st *state, start int, text string) {
	st.replace(start, st.cursor, []rune(text))
	e.redraw(st)
}

// suffixFor is what follows a single completion: nothing after a
// directory (more may be typed inside it), a space after anything else.
func suffixFor(cand string) string {
	if strings.HasSuffix(cand, "/") {
		return ""
	}
	return " "
}

func (e *Editor) width() int {
	if e.columns == nil {
		return 80
	}
	if w := e.columns(); w > 0 {
		return w
	}
	return 80
}
