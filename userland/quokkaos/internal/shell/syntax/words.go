package syntax

import "strings"

// specialParams are the one-character special parameters ($0 is a digit).
const specialParams = "@*#?-$!"

// partsBuilder collects a word's parts, merging adjacent literal bytes.
type partsBuilder struct {
	parts []WordPart
	lit   strings.Builder
}

func (b *partsBuilder) litByte(c byte) { b.lit.WriteByte(c) }

// add appends a non-literal part after any pending literal text.
func (b *partsBuilder) add(part WordPart) {
	b.flush()
	b.parts = append(b.parts, part)
}

func (b *partsBuilder) flush() {
	if b.lit.Len() > 0 {
		b.parts = append(b.parts, &Lit{Value: b.lit.String()})
		b.lit.Reset()
	}
}

func (b *partsBuilder) finish() []WordPart {
	b.flush()
	return b.parts
}

// wordParts reads parts until what ends a word in mode; the terminator
// itself is left for the caller.
func (p *Parser) wordParts(mode wordMode) ([]WordPart, error) {
	var b partsBuilder
	for !p.eof() && !endsWord(p.src[p.pos], mode) {
		if err := p.wordChar(&b, mode); err != nil {
			return nil, err
		}
	}
	return b.finish(), nil
}

// endsWord reports whether c ends a word read in mode.
func endsWord(c byte, mode wordMode) bool {
	switch mode {
	case modeUnquoted:
		return strings.IndexByte(" \t\n;&|()<>", c) >= 0
	case modeDouble:
		return c == '"'
	case modeParamArg, modeParamArgDouble:
		return c == '}'
	}
	return false
}

// wordChar reads one element of a word: an expansion, a quoted string, an
// escape or a literal byte.
func (p *Parser) wordChar(b *partsBuilder, mode wordMode) error {
	c := p.src[p.pos]
	switch {
	case c == '$':
		return p.dollar(b, mode)
	case c == '`':
		return p.backquote(b, mode)
	case c == '\\':
		p.backslash(b, mode)
		return nil
	case c == '\'' && (mode == modeUnquoted || mode == modeParamArg):
		return p.singleQuoted(b)
	case c == '"' && mode != modeDouble && mode != modeHereDoc:
		return p.doubleQuoted(b)
	}
	b.litByte(c)
	p.advance()
	return nil
}

// backslash reads an escape. Unquoted, it quotes any byte; inside double
// quotes and here-documents only $ ` \ (and " or } where they would end the
// text); a backslash-newline is removed everywhere.
func (p *Parser) backslash(b *partsBuilder, mode wordMode) {
	p.advance()
	if p.eof() {
		b.litByte('\\')
		return
	}
	c := p.src[p.pos]
	switch {
	case c == '\n':
		p.advance()
	case mode == modeUnquoted || mode == modeParamArg || escapable(c, mode):
		b.add(&Quoted{Value: string(c)})
		p.advance()
	default:
		b.litByte('\\')
	}
}

// escapable reports whether a backslash quotes c inside quotes or a body.
func escapable(c byte, mode wordMode) bool {
	switch c {
	case '$', '`', '\\':
		return true
	case '"':
		return mode != modeHereDoc
	case '}':
		return mode == modeParamArgDouble
	}
	return false
}

// singleQuoted reads '…': literal text, up to the next quote.
func (p *Parser) singleQuoted(b *partsBuilder) error {
	line := p.line
	p.advance()
	end := strings.IndexByte(p.src[p.pos:], '\'')
	if end < 0 {
		return &Error{Line: line, Msg: unterminated('\''), Incomplete: true}
	}
	text := p.src[p.pos : p.pos+end]
	for range end + 1 {
		p.advance()
	}
	b.add(&Quoted{Value: text})
	return nil
}

// doubleQuoted reads "…".
func (p *Parser) doubleQuoted(b *partsBuilder) error {
	line := p.line
	p.advance()
	parts, err := p.wordParts(modeDouble)
	if err != nil {
		return err
	}
	if p.eof() {
		return &Error{Line: line, Msg: unterminated('"'), Incomplete: true}
	}
	p.advance()
	b.add(&DoubleQuoted{Parts: parts})
	return nil
}

// dollar reads what follows a $: a parameter, a substitution, or nothing
// (a literal $).
func (p *Parser) dollar(b *partsBuilder, mode wordMode) error {
	p.advance()
	c := p.at(0)
	switch {
	case p.eof():
		b.litByte('$')
	case c == '{':
		return p.braceParam(b, mode)
	case c == '(' && p.isArith():
		return p.arith(b)
	case c == '(':
		return p.cmdSubst(b)
	case isNameStart(c):
		b.add(&ParamExp{Name: p.readName()})
	case isDigit(c) || strings.IndexByte(specialParams, c) >= 0:
		p.advance()
		b.add(&ParamExp{Name: string(c)})
	default:
		b.litByte('$')
	}
	return nil
}

// readName consumes a variable name.
func (p *Parser) readName() string {
	start := p.pos
	for !p.eof() && isNameByte(p.src[p.pos]) {
		p.advance()
	}
	return p.src[start:p.pos]
}

// cmdSubst reads $( … ): the statements inside, parsed by this parser up to
// the matching parenthesis.
func (p *Parser) cmdSubst(b *partsBuilder) error {
	line := p.line
	p.advance()
	if err := p.enter(); err != nil {
		return err
	}
	defer p.leave()
	p.open = append(p.open, openConstruct{word: ")", line: line})
	defer func() { p.open = p.open[:len(p.open)-1] }()
	saved := p.tok
	p.tok = nil
	stmts, err := p.list(isCloseParen)
	if err != nil {
		return err
	}
	if err := p.expectOp(")"); err != nil {
		return err
	}
	p.tok = saved
	b.add(&CmdSubst{Stmts: stmts})
	return nil
}

// isArith reports whether the $( at the current position opens $(( … )):
// whether the parenthesis after it is closed by a )) at depth zero.
func (p *Parser) isArith() bool {
	if p.at(1) != '(' {
		return false
	}
	return arithEnd(p.src, p.pos+2) >= 0
}

// arith reads $(( … )); the expression text is parsed like a here-document
// body, for its expansions.
func (p *Parser) arith(b *partsBuilder) error {
	line := p.line
	end := arithEnd(p.src, p.pos+2)
	text := p.src[p.pos+2 : end]
	for p.pos < end+2 {
		p.advance()
	}
	if err := p.enter(); err != nil {
		return err
	}
	defer p.leave()
	parts, err := p.sub(text, line).wordParts(modeHereDoc)
	if err != nil {
		return err
	}
	b.add(&ArithExp{Expr: &Word{Parts: parts}})
	return nil
}

// backquote reads `…`: its backslashes are undone (\$ \` \\, and \" inside
// double quotes) and the result parsed as a command list.
func (p *Parser) backquote(b *partsBuilder, mode wordMode) error {
	line := p.line
	p.advance()
	text, ok := p.backquoteText(mode == modeDouble || mode == modeParamArgDouble)
	if !ok {
		return &Error{Line: line, Msg: unterminated('`'), Incomplete: true}
	}
	if err := p.enter(); err != nil {
		return err
	}
	defer p.leave()
	stmts, err := p.sub(text, line).parseAll()
	if err != nil {
		return err
	}
	b.add(&CmdSubst{Stmts: stmts})
	return nil
}

// backquoteText reads up to the closing backquote and undoes the escapes.
func (p *Parser) backquoteText(inDouble bool) (string, bool) {
	var raw strings.Builder
	for !p.eof() {
		c := p.src[p.pos]
		p.advance()
		if c == '`' {
			return raw.String(), true
		}
		if n := p.at(0); c == '\\' && (n == '$' || n == '`' || n == '\\' || n == '"' && inDouble) {
			c = n
			p.advance()
		}
		raw.WriteByte(c)
	}
	return "", false
}
