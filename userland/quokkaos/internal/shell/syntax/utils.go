package syntax

import (
	"fmt"
	"strings"
)

// closingWords are reserved words that end a construct and so cannot start
// a command.
var closingWords = map[string]bool{
	"then": true, "else": true, "elif": true, "fi": true, "do": true, "done": true, "esac": true, "}": true,
}

// openingWords are the reserved words that start a compound command.
var openingWords = map[string]bool{
	"if": true, "while": true, "until": true, "for": true, "case": true, "{": true,
}

// isOp reports whether t is the operator op.
func isOp(t *token, op string) bool { return t.kind == tokOp && t.op == op }

// isCloseParen reports whether t is ")".
func isCloseParen(t *token) bool { return isOp(t, ")") }

// isReserved reports whether t is the reserved word w: an unquoted literal
// word in a place where a command could start.
func isReserved(t *token, w string) bool { return t.kind == tokWord && t.isLit && t.lit == w }

// reservedStop is a list terminator accepting any of the reserved words.
func reservedStop(words ...string) func(*token) bool {
	return func(t *token) bool {
		for _, w := range words {
			if isReserved(t, w) {
				return true
			}
		}
		return false
	}
}

// isCompoundStart reports whether t opens a compound command.
func isCompoundStart(t *token) bool {
	return isOp(t, "(") || t.kind == tokWord && t.isLit && openingWords[t.lit]
}

// isRedirOp reports whether op is a redirection operator.
func isRedirOp(op string) bool {
	_, ok := redirOps[op]
	return ok
}

// literal is a word's text when it is a single unquoted literal.
func literal(w *Word) (string, bool) {
	if len(w.Parts) != 1 {
		return "", false
	}
	lit, ok := w.Parts[0].(*Lit)
	if !ok {
		return "", false
	}
	return lit.Value, true
}

// assignment splits NAME=value from a word, or is nil when the word is not
// an assignment (the name must be unquoted and valid).
func assignment(w *Word) *Assign {
	if len(w.Parts) == 0 {
		return nil
	}
	lit, ok := w.Parts[0].(*Lit)
	if !ok {
		return nil
	}
	name, rest, found := strings.Cut(lit.Value, "=")
	if !found || !isName(name) {
		return nil
	}
	value := &Word{}
	if rest != "" {
		value.Parts = append(value.Parts, &Lit{Value: rest})
	}
	value.Parts = append(value.Parts, w.Parts[1:]...)
	return &Assign{Name: name, Value: value}
}

// IsName reports whether s is a valid variable name.
func IsName(s string) bool { return isName(s) }

func isName(s string) bool {
	if s == "" || !isNameStart(s[0]) {
		return false
	}
	for i := 1; i < len(s); i++ {
		if !isNameByte(s[i]) {
			return false
		}
	}
	return true
}

func isNameStart(c byte) bool { return c == '_' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' }
func isNameByte(c byte) bool  { return isNameStart(c) || isDigit(c) }
func isDigit(c byte) bool     { return c >= '0' && c <= '9' }

// isAllDigits reports whether s is a non-empty run of digits.
func isAllDigits(s string) bool {
	for i := 0; i < len(s); i++ {
		if !isDigit(s[i]) {
			return false
		}
	}
	return s != ""
}

// arithEnd is the index of the first ) of the )) closing a $(( whose
// expression starts at from, or -1 when the parentheses do not close that
// way (then it is a command substitution holding a subshell).
func arithEnd(src string, from int) int {
	depth := 0
	for i := from; i < len(src); i++ {
		switch src[i] {
		case '(':
			depth++
		case ')':
			if depth == 0 {
				return closesArith(src, i)
			}
			depth--
		case '\\':
			i++
		}
	}
	return -1
}

// closesArith is i when the ) at i is followed by another, else -1.
func closesArith(src string, i int) int {
	if i+1 < len(src) && src[i+1] == ')' {
		return i
	}
	return -1
}

// unterminated is bash's message for a quote or bracket never closed.
func unterminated(c byte) string {
	return fmt.Sprintf("unexpected EOF while looking for matching `%c'", c)
}

// sourceLine is line n of src (1-based), "" past the end.
func sourceLine(src string, n int) string {
	for i := 1; i < n; i++ {
		nl := strings.IndexByte(src, '\n')
		if nl < 0 {
			return ""
		}
		src = src[nl+1:]
	}
	line, _, _ := strings.Cut(src, "\n")
	return line
}

// sprintf is fmt.Sprintf, named for the messages it fills.
func sprintf(format string, args ...any) string { return fmt.Sprintf(format, args...) }
