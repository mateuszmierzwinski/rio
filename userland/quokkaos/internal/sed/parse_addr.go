package sed

import "regexp"

// rangeEndMarks are the marks that make a second address relative.
var rangeEndMarks = map[byte]addrKind{'+': addrPlus, '~': addrTilde}

// parseAddresses reads a command's zero, one or two addresses.
func (p *parser) parseAddresses(c *command) error {
	a1, err := p.parseAddress()
	if err != nil || a1 == nil {
		return err
	}
	c.a1 = a1
	p.skipBlanks()
	if p.peekIs(',') {
		p.pos++
		p.skipBlanks()
		c.a2, err = p.parseSecondAddress()
	}
	return err
}

// checkLineZero allows line 0 only as 0,/RE/; GNU checks it once the
// command letter is read.
func (p *parser) checkLineZero(c *command) error {
	if c.a1 == nil {
		return nil
	}
	zero := c.a1.kind == addrLine && c.a1.n == 0
	if c.a2 != nil && c.a2.kind == addrLine && c.a2.n == 0 {
		return p.fail(msgLineZero)
	}
	if !zero {
		return nil
	}
	if c.a2 == nil || c.a2.kind != addrRegex {
		return p.fail(msgLineZero)
	}
	c.a1.kind = addrZero
	return nil
}

// parseAddress reads N, first~step, $, /RE/ or \cREc; nil when the
// command has no address.
func (p *parser) parseAddress() (*address, error) {
	if p.eof() {
		return nil, nil
	}
	switch c := p.src[p.pos]; {
	case isDigit(c):
		return p.parseLineAddress(), nil
	case c == '$':
		p.pos++
		return &address{kind: addrLast}, nil
	case c == '/':
		p.pos++
		return p.parseRegexAddress('/')
	case c == '\\':
		p.pos++
		if p.eof() || p.peekIs('\n') || p.peekIs('\\') {
			return nil, p.fail(msgUntermAddr)
		}
		return p.parseRegexAddress(p.next())
	}
	return nil, nil
}

// parseLineAddress reads N or first~step.
func (p *parser) parseLineAddress() *address {
	n, _ := p.readNumber()
	if !p.peekIs('~') {
		return &address{kind: addrLine, n: n}
	}
	p.pos++
	step, _ := p.readNumber()
	return &address{kind: addrStep, n: n, step: step}
}

// parseSecondAddress reads what follows the comma: +N, ~N or an address.
func (p *parser) parseSecondAddress() (*address, error) {
	if !p.eof() {
		if kind, ok := rangeEndMarks[p.src[p.pos]]; ok {
			p.pos++
			n, ok := p.readNumber()
			if !ok {
				return nil, p.fail(msgUnexpectedComma)
			}
			return &address{kind: kind, n: n}, nil
		}
	}
	a, err := p.parseAddress()
	if err == nil && (a == nil || a.kind == addrStep) {
		return nil, p.fail(msgUnexpectedComma)
	}
	return a, err
}

// parseRegexAddress reads a regex address's body after its opening
// delimiter, then its I and M flags, and compiles it.
func (p *parser) parseRegexAddress(delim byte) (*address, error) {
	raw, ok := p.readDelimited(delim)
	if !ok {
		return nil, p.fail(msgUntermAddr)
	}
	var icase, multi bool
	for p.peekIs('I') || p.peekIs('M') {
		if p.next() == 'I' {
			icase = true
		} else {
			multi = true
		}
	}
	re, err := p.compile(raw, icase, multi)
	if err != nil {
		return nil, err
	}
	return &address{kind: addrRegex, re: re}, nil
}

// readDelimited reads up to the unescaped delim, which it consumes. An
// escaped delimiter becomes the delimiter itself and a backslash-newline
// becomes \n; other escapes are kept for the regex or replacement. ok is
// false at the end of the script or an unescaped newline.
func (p *parser) readDelimited(delim byte) (string, bool) {
	var b []byte
	for !p.eof() {
		c := p.next()
		switch {
		case c == delim:
			return string(b), true
		case c == '\n':
			return "", false
		case c == '\\' && !p.eof():
			b = appendEscape(b, p.next(), delim)
		default:
			b = append(b, c)
		}
	}
	return "", false
}

// appendEscape appends a backslash and d as readDelimited keeps them.
func appendEscape(b []byte, d, delim byte) []byte {
	switch d {
	case delim:
		return append(b, d)
	case '\n':
		return append(b, '\\', 'n')
	}
	return append(b, '\\', d)
}

// compile compiles a regex in the script's dialect; nil for the empty one.
func (p *parser) compile(raw string, icase, multi bool) (*regexp.Regexp, error) {
	if raw == "" {
		return nil, nil
	}
	re, err := compileRegex(raw, p.ere, icase, multi)
	if err != nil {
		return nil, p.fail(err.Error())
	}
	return re, nil
}
