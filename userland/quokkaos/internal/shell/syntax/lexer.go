package syntax

import (
	"fmt"
	"strings"
)

// operators are the operator tokens, longest first so a prefix never wins.
var operators = []string{
	"&&", "||", ";;", "<<-", "<<", ">>", "<&", ">&", "<>", ">|",
	"&", "|", ";", "<", ">", "(", ")",
}

// Parser reads statements from one source text. It is used by one goroutine.
type Parser struct {
	src     string
	pos     int
	line    int
	tok     *token
	pending []*hereDocReq
	open    []openConstruct
	cfg     Config
	shared  *shared
}

// NewParser returns a parser over src.
func NewParser(src string, cfg Config) *Parser {
	if cfg.MaxDepth <= 0 {
		cfg.MaxDepth = defaultMaxDepth
	}
	return &Parser{src: src, line: max(cfg.Line, 1), cfg: cfg, shared: &shared{}}
}

// Warnings are the non-fatal problems seen so far (a here-document ended by
// end of file), in bash's words.
func (p *Parser) Warnings() []string { return p.shared.warnings }

// sub is a parser for text found inside this one (a backquoted command, a
// here-document body), sharing its depth and warnings.
func (p *Parser) sub(src string, line int) *Parser {
	return &Parser{src: src, line: line, cfg: Config{MaxDepth: p.cfg.MaxDepth}, shared: p.shared}
}

// peek is the next token, read once and kept until next takes it.
func (p *Parser) peek() (*token, error) {
	if p.tok == nil {
		t, err := p.lex()
		if err != nil {
			return nil, err
		}
		p.tok = t
	}
	return p.tok, nil
}

// next takes the next token.
func (p *Parser) next() (*token, error) {
	t, err := p.peek()
	p.tok = nil
	return t, err
}

// advance moves past one byte, counting lines.
func (p *Parser) advance() {
	if p.pos < len(p.src) {
		if p.src[p.pos] == '\n' {
			p.line++
		}
		p.pos++
	}
}

// at is the byte at offset i from the current position, 0 past the end.
func (p *Parser) at(i int) byte {
	if p.pos+i < len(p.src) {
		return p.src[p.pos+i]
	}
	return 0
}

// eof reports whether the source is used up.
func (p *Parser) eof() bool { return p.pos >= len(p.src) }

// lex reads one token.
func (p *Parser) lex() (*token, error) {
	p.skipBlanks()
	line, start := p.line, p.pos
	switch {
	case p.eof():
		return &token{kind: tokEOF, raw: "end of file", line: line}, p.readHereDocs()
	case p.src[p.pos] == '\n':
		p.advance()
		return &token{kind: tokNewline, raw: "newline", line: line}, p.readHereDocs()
	}
	if op := p.matchOperator(); op != "" {
		return &token{kind: tokOp, op: op, raw: op, line: line}, nil
	}
	return p.lexWord(start, line)
}

// skipBlanks skips spaces, tabs, line continuations and a comment.
func (p *Parser) skipBlanks() {
	for !p.eof() {
		switch c := p.src[p.pos]; {
		case c == ' ' || c == '\t':
			p.advance()
		case c == '\\' && p.at(1) == '\n':
			p.advance()
			p.advance()
		case c == '#':
			for !p.eof() && p.src[p.pos] != '\n' {
				p.advance()
			}
		default:
			return
		}
	}
}

// matchOperator consumes an operator at the current position ("" if none).
func (p *Parser) matchOperator() string {
	for _, op := range operators {
		if strings.HasPrefix(p.src[p.pos:], op) {
			p.pos += len(op)
			return op
		}
	}
	return ""
}

// lexWord reads a word; digits directly before < or > are an IO number.
func (p *Parser) lexWord(start, line int) (*token, error) {
	parts, err := p.wordParts(modeUnquoted)
	if err != nil {
		return nil, err
	}
	if p.pos == start {
		p.advance() // unreachable by construction; guarantees progress
		return nil, p.errorf(line, msgUnexpected, p.src[start:p.pos])
	}
	w := &Word{Parts: parts}
	t := &token{kind: tokWord, word: w, raw: p.src[start:p.pos], line: line}
	t.lit, t.isLit = literal(w)
	if t.isLit && isAllDigits(t.lit) && (p.at(0) == '<' || p.at(0) == '>') {
		t.kind = tokIONumber
	}
	return t, nil
}

// errorf is a syntax error at line.
func (p *Parser) errorf(line int, format string, args ...any) error {
	return &Error{Line: line, Msg: fmt.Sprintf(format, args...)}
}

// enter counts one more level of nesting and refuses past the limit.
func (p *Parser) enter() error {
	p.shared.depth++
	if p.shared.depth > p.cfg.MaxDepth {
		return &Error{Line: p.line, Msg: msgTooDeep}
	}
	return nil
}

// leave undoes enter.
func (p *Parser) leave() { p.shared.depth-- }
