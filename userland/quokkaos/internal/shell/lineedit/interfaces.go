// Package lineedit reads one command line from a terminal in raw mode:
// cursor movement, history and TAB completion, drawn with ANSI sequences.
// It knows nothing about the shell; what a word completes to is asked of
// a Completer.
package lineedit

// Completer answers what the word before the cursor may become.
type Completer interface {
	// Complete looks at line up to cursor (in runes) and returns where the
	// word being completed starts and the whole words it may become.
	Complete(line []rune, cursor int) (start int, candidates []string)
}
