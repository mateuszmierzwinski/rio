package sed

import "fmt"

// sFlags are the s command's flags, by letter.
var sFlags = map[byte]sFlagParser{
	'g': globalFlag{}, 'p': printFlag{}, 'i': caseFlag{}, 'I': caseFlag{},
	'm': multilineFlag{}, 'M': multilineFlag{}, 'e': execFlag{}, 'w': writeFlag{},
	'0': nthFlag{}, '1': nthFlag{}, '2': nthFlag{}, '3': nthFlag{}, '4': nthFlag{},
	'5': nthFlag{}, '6': nthFlag{}, '7': nthFlag{}, '8': nthFlag{}, '9': nthFlag{},
}

// substParser is s/RE/REPLACEMENT/FLAGS.
type substParser struct{}

func (substParser) addrLimit() (int, string) { return 2, "" }

// parse reads the three parts, then compiles the regex under its flags and
// checks the replacement's references against its groups.
func (substParser) parse(p *parser, c *command) error {
	raw, repl, err := p.readTwoParts(msgUntermS)
	if err != nil {
		return err
	}
	s := &substitution{nth: 1}
	s.repl, s.maxRef = parseReplacement(repl)
	if err := p.readSFlags(s); err != nil {
		return err
	}
	if s.re, err = p.compile(raw, s.icase, s.multiline); err != nil {
		return err
	}
	if s.re != nil && s.maxRef > s.re.NumSubexp() {
		return p.fail(fmt.Sprintf(msgBadRef, s.maxRef))
	}
	c.sub = s
	return nil
}

// readTwoParts reads s and y's delimiter and two delimited parts.
func (p *parser) readTwoParts(unterminated string) (string, string, error) {
	if p.eof() || p.peekIs('\n') || p.peekIs('\\') {
		return "", "", p.fail(unterminated)
	}
	delim := p.next()
	first, ok := p.readDelimited(delim)
	if !ok {
		return "", "", p.fail(unterminated)
	}
	second, ok := p.readDelimited(delim)
	if !ok {
		return "", "", p.fail(unterminated)
	}
	return first, second, nil
}

// readSFlags reads the flags up to the end of the command.
func (p *parser) readSFlags(s *substitution) error {
	for !p.eof() {
		flag := p.src[p.pos]
		h, ok := sFlags[flag]
		if !ok {
			return p.endSFlags()
		}
		p.pos++
		if err := h.apply(p, s, flag); err != nil {
			return err
		}
		if flag == 'w' {
			return nil
		}
	}
	return nil
}

// endSFlags is endCommand worded as GNU words a bad s flag.
func (p *parser) endSFlags() error {
	if err := p.endCommand(); err != nil {
		return p.fail(msgUnknownSOpt)
	}
	return nil
}

// globalFlag is g.
type globalFlag struct{}

// apply sets global, once.
func (globalFlag) apply(p *parser, s *substitution, _ byte) error {
	if s.global {
		return p.fail(msgMultipleG)
	}
	s.global = true
	return nil
}

// printFlag is p.
type printFlag struct{}

// apply sets print, once.
func (printFlag) apply(p *parser, s *substitution, _ byte) error {
	if s.print {
		return p.fail(msgMultipleP)
	}
	s.print = true
	return nil
}

// caseFlag is i and I.
type caseFlag struct{}

func (caseFlag) apply(_ *parser, s *substitution, _ byte) error { s.icase = true; return nil }

// multilineFlag is m and M.
type multilineFlag struct{}

func (multilineFlag) apply(_ *parser, s *substitution, _ byte) error { s.multiline = true; return nil }

// execFlag is e, which would run the pattern space as a command: refused.
type execFlag struct{}

func (execFlag) apply(p *parser, _ *substitution, _ byte) error { return p.fail(msgEFlag) }

// writeFlag is w FILE, which runs to the end of the line.
type writeFlag struct{}

// apply reads the file name.
func (writeFlag) apply(p *parser, s *substitution, _ byte) error {
	name, err := p.readFileName()
	if err != nil {
		return err
	}
	s.wfile = name
	p.prog.wfiles = append(p.prog.wfiles, name)
	return nil
}

// nthFlag is N: replace the Nth match (and later ones with g).
type nthFlag struct{}

// apply reads the number, refusing 0 and a second one.
func (nthFlag) apply(p *parser, s *substitution, _ byte) error {
	p.pos--
	n, _ := p.readNumber()
	switch {
	case s.hasNth:
		return p.fail(msgMultipleN)
	case n == 0:
		return p.fail(msgZeroNth)
	}
	s.nth, s.hasNth = n, true
	return nil
}

// translitParser is y/SOURCE/DEST/.
type translitParser struct{}

func (translitParser) addrLimit() (int, string) { return 2, "" }

// parse reads both strings and builds the table.
func (translitParser) parse(p *parser, c *command) error {
	from, to, err := p.readTwoParts(msgUntermY)
	if err != nil {
		return err
	}
	tab, ok := buildTranslit(from, to)
	if !ok {
		return p.fail(msgYLengths)
	}
	c.ytab = tab
	return p.endCommand()
}
