package syntax

import "strings"

// simpleParamOps are the one-character operators of ${x-w}, which also take
// a leading colon.
var simpleParamOps = map[byte]ParamOp{
	'-': ParamDefault, '=': ParamAssign, '+': ParamAlternate, '?': ParamError,
}

// braceParam reads ${ … }.
func (p *Parser) braceParam(b *partsBuilder, mode wordMode) error {
	start := p.pos
	p.advance()
	if err := p.enter(); err != nil {
		return err
	}
	defer p.leave()
	pe, err := p.paramHead(start)
	if err != nil {
		return p.badParam(b, start, err)
	}
	if pe.Op != ParamPlain && pe.Op != ParamLength {
		if pe.Arg, err = p.paramArg(mode); err != nil {
			return err
		}
	}
	if p.at(0) != '}' {
		return p.badParam(b, start, p.badSubst(start))
	}
	p.advance()
	b.add(pe)
	return nil
}

// paramHead reads the name and operator of ${ … }.
func (p *Parser) paramHead(start int) (*ParamExp, error) {
	if p.at(0) == '#' && p.isLengthForm() {
		p.advance()
		return &ParamExp{Name: p.paramName(), Op: ParamLength}, nil
	}
	name := p.paramName()
	if name == "" {
		return nil, p.badSubst(start)
	}
	op, colon, ok := p.paramOp()
	if !ok {
		return nil, p.badSubst(start)
	}
	return &ParamExp{Name: name, Op: op, Colon: colon}, nil
}

// isLengthForm reports whether the # after ${ means ${#x} rather than the
// parameter $# itself (${#}, ${#-w}).
func (p *Parser) isLengthForm() bool {
	n := p.at(1)
	if isNameStart(n) || isDigit(n) {
		return true
	}
	return n != 0 && strings.IndexByte(specialParams, n) >= 0 && p.at(2) == '}'
}

// paramName reads a name, a positional number (all its digits) or a special
// parameter; "" when there is none.
func (p *Parser) paramName() string {
	c := p.at(0)
	switch {
	case p.eof():
		return ""
	case isNameStart(c):
		return p.readName()
	case isDigit(c):
		start := p.pos
		for !p.eof() && isDigit(p.src[p.pos]) {
			p.advance()
		}
		return p.src[start:p.pos]
	case strings.IndexByte(specialParams, c) >= 0:
		p.advance()
		return string(c)
	}
	return ""
}

// paramOp reads the operator after the name; ok is false for one this
// shell does not have.
func (p *Parser) paramOp() (ParamOp, bool, bool) {
	c := p.at(0)
	if c == '}' {
		return ParamPlain, false, true
	}
	colon := c == ':'
	if colon {
		p.advance()
		c = p.at(0)
	}
	if op, ok := simpleParamOps[c]; ok {
		p.advance()
		return op, colon, true
	}
	if colon || c != '#' && c != '%' {
		return 0, false, false
	}
	p.advance()
	long := p.at(0) == c
	if long {
		p.advance()
	}
	return trimOp(c, long), false, true
}

// trimOp is the operator of ${x#p}, ${x##p}, ${x%p} or ${x%%p}.
func trimOp(c byte, long bool) ParamOp {
	switch {
	case c == '#' && long:
		return ParamTrimPrefixLong
	case c == '#':
		return ParamTrimPrefix
	case long:
		return ParamTrimSuffixLong
	}
	return ParamTrimSuffix
}

// paramArg reads the word after the operator, up to the closing brace.
func (p *Parser) paramArg(mode wordMode) (*Word, error) {
	argMode := modeParamArg
	if mode != modeUnquoted && mode != modeParamArg {
		argMode = modeParamArgDouble
	}
	parts, err := p.wordParts(argMode)
	if err != nil {
		return nil, err
	}
	return &Word{Parts: parts}, nil
}

// badSubst is the error for a ${ … } this shell cannot read; one with no
// closing brace at all is incomplete instead.
func (p *Parser) badSubst(start int) error {
	end := strings.IndexByte(p.src[start:], '}')
	if end < 0 {
		return &Error{Line: p.line, Msg: unterminated('}'), Incomplete: true}
	}
	return p.errorf(p.line, msgBadSubst, p.src[start+1:start+end])
}

// badParam turns a ${…} this shell cannot read into a ParamBad part that
// fails when it is expanded — bash's behaviour — so a script that never
// reaches it still runs. One without a closing brace stays an error.
func (p *Parser) badParam(b *partsBuilder, start int, err error) error {
	end := strings.IndexByte(p.src[start:], '}')
	if end < 0 {
		return err
	}
	for p.pos < start+end+1 {
		p.advance()
	}
	b.add(&ParamExp{Name: p.src[start+1 : start+end], Op: ParamBad})
	return nil
}
