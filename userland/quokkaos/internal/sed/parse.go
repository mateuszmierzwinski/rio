package sed

import (
	"fmt"
	"strings"
)

// maxBlockDepth bounds { nesting: a script is data an attacker may write.
const maxBlockDepth = 256

// parser reads a whole script, joined from its -e and -f sources, into a
// program. It is separate from the machine that runs one.
type parser struct {
	src     string
	pos     int
	ere     bool
	sandbox bool
	prog    program
	blocks  []int
	labels  map[string]int
}

// parseScript is src as a program, or the first error in it.
func parseScript(src string, o *options) (*program, error) {
	p := &parser{src: src, ere: o.extended, sandbox: o.sandbox, labels: map[string]int{}}
	p.prog.quiet = src == "#n" || strings.HasPrefix(src, "#n\n")
	if err := p.parseAll(); err != nil {
		return nil, err
	}
	return &p.prog, nil
}

// parseAll reads every command, then checks the blocks closed and resolves
// the labels.
func (p *parser) parseAll() error {
	for p.skipSeparators() {
		if err := p.parseCommand(); err != nil {
			return err
		}
	}
	if len(p.blocks) > 0 {
		return &scriptError{pos: 0, msg: msgUnmatchedOpen, located: true}
	}
	return p.resolveLabels()
}

// skipSeparators skips white space, semicolons and comments; it is false
// at the end of the script.
func (p *parser) skipSeparators() bool {
	for !p.eof() {
		c := p.src[p.pos]
		switch {
		case c == '#':
			p.skipLine()
		case c == ';' || isSpace(c):
			p.pos++
		default:
			return true
		}
	}
	return false
}

// parseCommand reads one command: its addresses, !, letter and arguments.
func (p *parser) parseCommand() error {
	c := &command{}
	if err := p.parseAddresses(c); err != nil {
		return err
	}
	if err := p.parseNegation(c); err != nil {
		return err
	}
	h, err := p.readCommandLetter(c)
	if err != nil {
		return err
	}
	if err := h.parse(p, c); err != nil {
		return err
	}
	p.prog.cmds = append(p.prog.cmds, c)
	return nil
}

// readCommandLetter reads the command letter and checks its addresses.
func (p *parser) readCommandLetter(c *command) (cmdParser, error) {
	if p.eof() {
		return nil, p.fail(msgMissingCommand)
	}
	c.name = p.next()
	h, ok := cmdParsers[c.name]
	if !ok {
		return nil, p.fail(fmt.Sprintf(msgUnknownCommand, c.name))
	}
	if err := p.checkLineZero(c); err != nil {
		return nil, err
	}
	return h, p.checkAddrCount(c, h)
}

// parseNegation reads the ! after the addresses, and blanks around it.
func (p *parser) parseNegation(c *command) error {
	p.skipBlanks()
	if !p.peekIs('!') {
		return nil
	}
	p.pos++
	c.negate = true
	p.skipBlanks()
	if p.peekIs('!') {
		p.pos++
		return p.fail(msgMultipleBang)
	}
	return nil
}

// checkAddrCount refuses more addresses than the command takes.
func (p *parser) checkAddrCount(c *command, h cmdParser) error {
	n := 0
	if c.a1 != nil {
		n++
	}
	if c.a2 != nil {
		n++
	}
	limit, msg := h.addrLimit()
	switch {
	case n <= limit:
		return nil
	case limit == 0:
		return p.fail(msg)
	}
	return p.fail(msgOneAddress)
}

// resolveLabels points each b, t and T at its label (or the end).
func (p *parser) resolveLabels() error {
	for _, c := range p.prog.cmds {
		if !isBranch(c.name) {
			continue
		}
		if c.text == "" {
			c.jump = len(p.prog.cmds)
			continue
		}
		at, ok := p.labels[c.text]
		if !ok {
			return &scriptError{msg: fmt.Sprintf(msgNoLabel, c.text)}
		}
		c.jump = at
	}
	return nil
}

// isBranch is whether a command letter is b, t or T.
func isBranch(name byte) bool { return name == 'b' || name == 't' || name == 'T' }

// eof is whether the whole script was read.
func (p *parser) eof() bool { return p.pos >= len(p.src) }

// next reads one byte.
func (p *parser) next() byte {
	c := p.src[p.pos]
	p.pos++
	return c
}

// peekIs is whether the next byte is c.
func (p *parser) peekIs(c byte) bool { return !p.eof() && p.src[p.pos] == c }

// skipBlanks skips spaces and tabs.
func (p *parser) skipBlanks() {
	for !p.eof() && isBlank(p.src[p.pos]) {
		p.pos++
	}
}

// skipLine skips to just after the next newline.
func (p *parser) skipLine() {
	for !p.eof() {
		if p.next() == '\n' {
			return
		}
	}
}

// readNumber reads a decimal number; ok is false when there is no digit.
func (p *parser) readNumber() (n int, ok bool) {
	for !p.eof() && isDigit(p.src[p.pos]) {
		if n < 1<<40 {
			n = n*10 + int(p.next()-'0')
		} else {
			p.pos++
		}
		ok = true
	}
	return n, ok
}

// readUntil reads to the end of the line, or to the first byte in stops,
// leaving that byte unread.
func (p *parser) readUntil(stops string) string {
	start := p.pos
	for !p.eof() && p.src[p.pos] != '\n' && strings.IndexByte(stops, p.src[p.pos]) < 0 {
		p.pos++
	}
	return p.src[start:p.pos]
}

// endCommand reads what may follow a command: blanks, then ; or a newline
// (consumed), or # or } (left for the main loop), or the end.
func (p *parser) endCommand() error {
	p.skipBlanks()
	if p.eof() || p.peekIs('#') || p.peekIs('}') {
		return nil
	}
	if p.peekIs(';') || p.peekIs('\n') {
		p.pos++
		return nil
	}
	p.pos++
	return p.fail(msgExtraChars)
}

// fail is a script error at the current place.
func (p *parser) fail(msg string) error {
	return &scriptError{pos: p.pos, msg: msg, located: true}
}
