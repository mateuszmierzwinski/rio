package sed

// cmdParsers are the commands sed knows, by letter, each with how its
// arguments are read.
var cmdParsers = map[byte]cmdParser{
	'{': blockOpenParser{}, '}': blockCloseParser{}, '#': commentParser{},
	'=': plainParser{2}, 'd': plainParser{2}, 'D': plainParser{2}, 'g': plainParser{2},
	'G': plainParser{2}, 'h': plainParser{2}, 'H': plainParser{2}, 'n': plainParser{2},
	'N': plainParser{2}, 'p': plainParser{2}, 'P': plainParser{2}, 'x': plainParser{2},
	'z': plainParser{2}, 'F': plainParser{2},
	'a': textParser{}, 'i': textParser{}, 'c': textParser{},
	'b': labelParser{}, 't': labelParser{}, 'T': labelParser{}, ':': colonParser{},
	'r': fileParser{}, 'R': fileParser{}, 'w': fileParser{}, 'W': fileParser{},
	'q': numberParser{1}, 'Q': numberParser{1}, 'l': numberParser{2},
	's': substParser{}, 'y': translitParser{}, 'e': refusedParser{},
}

// plainParser is a command with no arguments.
type plainParser struct{ addrs int }

func (h plainParser) addrLimit() (int, string)          { return h.addrs, "" }
func (h plainParser) parse(p *parser, _ *command) error { return p.endCommand() }

// numberParser is q, Q and l: an optional number.
type numberParser struct{ addrs int }

func (h numberParser) addrLimit() (int, string) { return h.addrs, "" }

// parse reads the optional number.
func (h numberParser) parse(p *parser, c *command) error {
	p.skipBlanks()
	c.num, c.hasNum = p.readNumber()
	return p.endCommand()
}

// blockOpenParser is {: it remembers where the block began.
type blockOpenParser struct{}

func (blockOpenParser) addrLimit() (int, string) { return 2, "" }

// parse pushes the block, refusing nesting deeper than maxBlockDepth.
func (blockOpenParser) parse(p *parser, _ *command) error {
	if len(p.blocks) >= maxBlockDepth {
		return p.fail(msgTooDeep)
	}
	p.blocks = append(p.blocks, len(p.prog.cmds))
	return nil
}

// blockCloseParser is }: it closes the innermost block.
type blockCloseParser struct{}

func (blockCloseParser) addrLimit() (int, string) { return 0, msgUnexpectedClose }

// parse pops the block and points its { here.
func (blockCloseParser) parse(p *parser, _ *command) error {
	n := len(p.blocks)
	if n == 0 {
		return p.fail(msgUnexpectedClose)
	}
	p.prog.cmds[p.blocks[n-1]].jump = len(p.prog.cmds)
	p.blocks = p.blocks[:n-1]
	return p.endCommand()
}

// commentParser is # after an address, which GNU refuses.
type commentParser struct{}

func (commentParser) addrLimit() (int, string)          { return 0, msgCommentNoAddr }
func (commentParser) parse(p *parser, _ *command) error { p.skipLine(); return nil }

// textParser is a, i and c: their text, in the POSIX form (a\ newline
// text) or GNU's one-liner (a text).
type textParser struct{}

func (textParser) addrLimit() (int, string) { return 2, "" }

// parse reads the text; GNU strips the one-liner's leading blanks but keeps
// those after a\.
func (textParser) parse(p *parser, c *command) error {
	p.skipBlanks()
	if p.peekIs('\\') {
		p.pos++
		if p.peekIs('\n') {
			p.pos++
		}
	}
	if p.eof() {
		return p.fail(msgExpectBackslash)
	}
	c.text = p.readText()
	return nil
}

// readText reads a, i and c's text to an unescaped newline: a
// backslash-newline continues it, \t and kin are their characters, and a
// backslash before anything else is dropped.
func (p *parser) readText() string {
	var b []byte
	for !p.eof() {
		ch := p.next()
		if ch == '\n' {
			break
		}
		if ch != '\\' || p.eof() {
			b = append(b, ch)
			continue
		}
		d := p.next()
		if e, ok := textEscapes[d]; ok {
			d = e
		}
		b = append(b, d)
	}
	return string(append(b, '\n'))
}

// labelParser is b, t and T: an optional label.
type labelParser struct{}

func (labelParser) addrLimit() (int, string) { return 2, "" }

// parse reads the label, which ends at a blank, ; or newline.
func (labelParser) parse(p *parser, c *command) error {
	p.skipBlanks()
	c.text = p.readUntil("; \t")
	return p.endCommand()
}

// colonParser is :label.
type colonParser struct{}

func (colonParser) addrLimit() (int, string) { return 0, msgColonNoAddr }

// parse reads and records the label.
func (colonParser) parse(p *parser, c *command) error {
	p.skipBlanks()
	c.text = p.readUntil("; \t")
	if c.text == "" {
		return p.fail(msgColonNoLabel)
	}
	p.labels[c.text] = len(p.prog.cmds)
	return p.endCommand()
}

// fileParser is r, R, w and W: a file name running to the end of the line.
type fileParser struct{}

func (fileParser) addrLimit() (int, string) { return 2, "" }

// parse reads the file name; w and W's files are opened before input.
func (fileParser) parse(p *parser, c *command) error {
	name, err := p.readFileName()
	if err != nil {
		return err
	}
	c.text = name
	if c.name == 'w' || c.name == 'W' {
		p.prog.wfiles = append(p.prog.wfiles, name)
	}
	return nil
}

// readFileName reads r/R/w/W's file name and the newline ending it,
// refusing them all under --sandbox.
func (p *parser) readFileName() (string, error) {
	if p.sandbox {
		return "", p.fail(msgSandbox)
	}
	p.skipBlanks()
	name := p.readUntil("")
	if !p.eof() {
		p.pos++
	}
	if name == "" {
		return "", p.fail(msgMissingFile)
	}
	return name, nil
}

// refusedParser is e, which would run a shell: not supported.
type refusedParser struct{}

func (refusedParser) addrLimit() (int, string)          { return 2, "" }
func (refusedParser) parse(p *parser, _ *command) error { return p.fail(msgECommand) }
