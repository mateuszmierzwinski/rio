// Package syntax reads shell source into a tree: a lexer that cuts it into
// tokens and words (lexer.go, words.go, heredoc.go), a recursive-descent
// parser for the POSIX grammar (parser.go, compound.go) and the tree itself
// (ast.go). Nothing here runs anything. Every error carries its line, input
// is bounded in nesting depth, and no input can make it panic.
package syntax

import "fmt"

// Error is source that does not parse.
type Error struct {
	Line int
	Msg  string
	// Source is the text of the offending line, which bash repeats after a
	// "near unexpected token" error; empty for other errors.
	Source string
	// Incomplete is set when the source ended in the middle of a construct:
	// an interactive shell reads another line and tries again.
	Incomplete bool
}

func (e *Error) Error() string { return fmt.Sprintf("line %d: %s", e.Line, e.Msg) }

// The messages, in bash's words where bash has them.
const (
	msgEOF          = "syntax error: unexpected end of file"
	msgUnexpected   = "syntax error near unexpected token `%s'"
	msgEOFIn        = "syntax error: unexpected end of file from `%s' command on line %d"
	msgUntermQuote  = "unexpected EOF while looking for matching `%c'"
	msgBadSubst     = "${%s}: bad substitution"
	msgTooDeep      = "syntax error: nesting too deep"
	msgBadName      = "`%s': not a valid identifier"
	msgHereDocEOF   = "warning: here-document at line %d delimited by end-of-file (wanted `%s')"
	msgFdOutOfRange = "%s: file descriptor out of range"
)
