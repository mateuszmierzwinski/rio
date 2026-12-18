package arith

import "strings"

// operators are the operator lexemes, longest first so a prefix never wins.
var operators = []string{
	"<<=", ">>=", "**", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "++", "--",
	"+=", "-=", "*=", "/=", "%=", "&=", "^=", "|=",
	"+", "-", "*", "/", "%", "<", ">", "&", "|", "^", "!", "~", "?", ":", "=", "(", ")", ",",
}

// lexer splits one expression into tokens.
type lexer struct {
	src  string
	pos  int
	prev tokenKind
}

// lex returns every token of expr, ending with tokEOF.
func lex(expr string) ([]token, error) {
	l := &lexer{src: expr, prev: tokOp}
	var toks []token
	for {
		t, err := l.next()
		if err != nil {
			return nil, err
		}
		toks = append(toks, t)
		if t.kind == tokEOF {
			return toks, nil
		}
		l.prev = t.kind
	}
}

// next reads one token.
func (l *lexer) next() (token, error) {
	for l.pos < len(l.src) && isSpace(l.src[l.pos]) {
		l.pos++
	}
	start := l.pos
	switch {
	case l.pos >= len(l.src):
		return token{kind: tokEOF, pos: start}, nil
	case isDigit(l.src[start]):
		return token{kind: tokNum, text: l.span(isNumberByte), pos: start}, nil
	case isNameStart(l.src[start]):
		return token{kind: tokName, text: l.span(isNameByte), pos: start}, nil
	}
	return l.operator(start)
}

// span consumes bytes while ok holds and returns them.
func (l *lexer) span(ok func(byte) bool) string {
	start := l.pos
	for l.pos < len(l.src) && ok(l.src[l.pos]) {
		l.pos++
	}
	return l.src[start:l.pos]
}

// operator reads an operator. ++ and -- are increments only next to a
// variable; anywhere else they are two signs, as bash reads them.
func (l *lexer) operator(start int) (token, error) {
	for _, op := range operators {
		if !strings.HasPrefix(l.src[start:], op) {
			continue
		}
		if (op == "++" || op == "--") && !l.isStep() {
			op = op[:1]
		}
		l.pos += len(op)
		return token{kind: tokOp, text: op, pos: start}, nil
	}
	return token{}, &Error{Msg: msgOperator, Token: l.src[start:]}
}

// isStep reports whether the ++ or -- at the current position touches a
// variable: after one (postfix) or before one (prefix).
func (l *lexer) isStep() bool {
	if l.prev == tokName {
		return true
	}
	if l.prev == tokNum {
		return false
	}
	rest := strings.TrimLeft(l.src[l.pos+2:], " \t\n")
	return rest != "" && isNameStart(rest[0])
}

func isSpace(c byte) bool     { return c == ' ' || c == '\t' || c == '\n' || c == '\r' }
func isDigit(c byte) bool     { return c >= '0' && c <= '9' }
func isNameStart(c byte) bool { return c == '_' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' }
func isNameByte(c byte) bool  { return isNameStart(c) || isDigit(c) }

// isNumberByte covers every digit of every base up to 64, and base#digits.
func isNumberByte(c byte) bool { return isNameByte(c) || c == '@' || c == '#' }
