package nanog

// buffer is the text: one rune slice per line, never empty (an empty file
// is one empty line).
type buffer struct {
	lines [][]rune
}

// position is a place in the buffer: a line and a rune index in it.
type position struct {
	row, col int
}

// key is one decoded keystroke: a rune to insert, or an action.
type key struct {
	action action
	r      rune
}

// action is what a key asks for.
type action int

const (
	actInsert action = iota
	actEnter
	actTab
	actBackspace
	actDelete
	actLeft
	actRight
	actUp
	actDown
	actHome
	actEnd
	actPageUp
	actPageDown
	actCut
	actPaste
	actSave
	actExit
	actSearch
	actHelp
	actPosition
	actCancel // ^C at a prompt; in the text it shows the position
	actIgnore
)

// prompt is a question on the status line: the text typed so far.
type prompt struct {
	label  string
	answer []rune
}
