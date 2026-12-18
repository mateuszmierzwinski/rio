package lineedit

// replace puts with in place of line[from:to] and leaves the cursor after it.
func (st *state) replace(from, to int, with []rune) {
	line := make([]rune, 0, len(st.line)-(to-from)+len(with))
	line = append(line, st.line[:from]...)
	line = append(line, with...)
	st.line = append(line, st.line[to:]...)
	st.cursor = from + len(with)
}

// moveTo puts the cursor at i, kept within the line.
func (st *state) moveTo(i int) {
	st.cursor = max(0, min(i, len(st.line)))
}
