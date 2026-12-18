package lineedit

// key is one decoded keystroke: a rune to insert, or an action.
type key struct {
	action action
	r      rune
}

// action is what a key asks the editor to do.
type action int

const (
	actInsert action = iota
	actEnter
	actInterrupt
	actEOF // ^D: end of input on an empty line, else delete under the cursor
	actBackspace
	actDelete
	actLeft
	actRight
	actHome
	actEnd
	actUp
	actDown
	actKillToEnd   // ^K
	actKillToStart // ^U
	actKillWord    // ^W
	actClear       // ^L
	actTab
	actIgnore
)

// state is the line being edited.
type state struct {
	prompt  string
	line    []rune
	cursor  int  // in runes, 0..len(line)
	tabbed  bool // the last key was TAB, so a second lists the candidates
	history int  // index into the history while browsing; len = the new line
	draft   []rune
}
