package lineedit

import (
	"io"
	"unicode"
)

// handlers is the key table. Read-only after package initialisation.
var handlers = map[action]keyHandler{
	actInsert: insertKey{}, actEnter: enterKey{}, actInterrupt: interruptKey{}, actEOF: eofKey{},
	actBackspace: backspaceKey{}, actDelete: deleteKey{}, actLeft: moveKey{by: -1}, actRight: moveKey{by: 1},
	actHome: homeKey{}, actEnd: endKey{}, actUp: historyKey{by: -1}, actDown: historyKey{by: 1},
	actKillToEnd: killToEndKey{}, actKillToStart: killToStartKey{}, actKillWord: killWordKey{},
	actClear: clearKey{}, actTab: tabKey{}, actIgnore: ignoreKey{},
}

type insertKey struct{}

func (insertKey) Handle(e *Editor, st *state, k key) (bool, error) {
	st.replace(st.cursor, st.cursor, []rune{k.r})
	e.redraw(st)
	return false, nil
}

type enterKey struct{}

func (enterKey) Handle(e *Editor, _ *state, _ key) (bool, error) {
	e.write("\n")
	return true, nil
}

type interruptKey struct{}

func (interruptKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	e.write("^C\n")
	st.line = nil
	return true, ErrInterrupted
}

// eofKey is ^D: the end of input on an empty line, else delete.
type eofKey struct{}

func (eofKey) Handle(e *Editor, st *state, k key) (bool, error) {
	if len(st.line) == 0 {
		e.write("\n")
		return true, io.EOF
	}
	return deleteKey{}.Handle(e, st, k)
}

type backspaceKey struct{}

func (backspaceKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	if st.cursor > 0 {
		st.replace(st.cursor-1, st.cursor, nil)
		e.redraw(st)
	}
	return false, nil
}

type deleteKey struct{}

func (deleteKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	if st.cursor < len(st.line) {
		st.replace(st.cursor, st.cursor+1, nil)
		e.redraw(st)
	}
	return false, nil
}

// moveKey moves the cursor one rune left (by -1) or right (by 1).
type moveKey struct{ by int }

func (m moveKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	st.moveTo(st.cursor + m.by)
	e.redraw(st)
	return false, nil
}

type homeKey struct{}

func (homeKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	st.moveTo(0)
	e.redraw(st)
	return false, nil
}

type endKey struct{}

func (endKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	st.moveTo(len(st.line))
	e.redraw(st)
	return false, nil
}

type killToEndKey struct{}

func (killToEndKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	st.replace(st.cursor, len(st.line), nil)
	e.redraw(st)
	return false, nil
}

type killToStartKey struct{}

func (killToStartKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	st.replace(0, st.cursor, nil)
	e.redraw(st)
	return false, nil
}

// killWordKey is ^W: the word before the cursor and the spaces after it.
type killWordKey struct{}

func (killWordKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	from := st.cursor
	for from > 0 && unicode.IsSpace(st.line[from-1]) {
		from--
	}
	for from > 0 && !unicode.IsSpace(st.line[from-1]) {
		from--
	}
	st.replace(from, st.cursor, nil)
	e.redraw(st)
	return false, nil
}

type clearKey struct{}

func (clearKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	e.write(clearScreen + st.prompt)
	e.redraw(st)
	return false, nil
}

// historyKey steps back (by -1) or forward (by 1) through the history,
// keeping the line being typed to come back to.
type historyKey struct{ by int }

func (h historyKey) Handle(e *Editor, st *state, _ key) (bool, error) {
	next := st.history + h.by
	if next < 0 || next > len(e.history) {
		return false, nil
	}
	if st.history == len(e.history) {
		st.draft = append([]rune(nil), st.line...)
	}
	st.history = next
	st.line = st.draft
	if next < len(e.history) {
		st.line = []rune(e.history[next])
	}
	st.line = append([]rune(nil), st.line...)
	st.cursor = len(st.line)
	e.redraw(st)
	return false, nil
}

type ignoreKey struct{}

func (ignoreKey) Handle(*Editor, *state, key) (bool, error) { return false, nil }
