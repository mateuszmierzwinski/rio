package syntax

// compoundCommand parses a compound command and its redirections.
func (p *Parser) compoundCommand() (*CompoundCommand, error) {
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	if err := p.enter(); err != nil {
		return nil, err
	}
	defer p.leave()
	p.open = append(p.open, openConstruct{word: t.raw, line: t.line})
	body, err := p.compoundBody(t)
	p.open = p.open[:len(p.open)-1]
	if err != nil {
		return nil, err
	}
	redirs, err := p.redirects()
	if err != nil {
		return nil, err
	}
	return &CompoundCommand{Body: body, Redirs: redirs, Line: t.line}, nil
}

// compoundBody parses the construct token t opens.
func (p *Parser) compoundBody(t *token) (Compound, error) {
	p.tok = nil
	if isOp(t, "(") {
		return p.subshell()
	}
	switch t.lit {
	case "{":
		return p.braceGroup()
	case "if":
		return p.ifClause()
	case "while", "until":
		return p.loopClause(t.lit == "until")
	case "for":
		return p.forClause()
	}
	return p.caseClause()
}

// subshell parses the rest of ( list ).
func (p *Parser) subshell() (Compound, error) {
	stmts, err := p.requiredList(isCloseParen)
	if err != nil {
		return nil, err
	}
	return &Subshell{Stmts: stmts}, p.expectOp(")")
}

// braceGroup parses the rest of { list; }.
func (p *Parser) braceGroup() (Compound, error) {
	stmts, err := p.requiredList(reservedStop("}"))
	if err != nil {
		return nil, err
	}
	return &BraceGroup{Stmts: stmts}, p.expectReserved("}")
}

// ifClause parses the rest of if … then … [elif …] [else …] fi.
func (p *Parser) ifClause() (Compound, error) {
	ic := &IfClause{}
	for {
		branch, err := p.condBranch()
		if err != nil {
			return nil, err
		}
		ic.Branches = append(ic.Branches, branch)
		t, err := p.next()
		if err != nil {
			return nil, err
		}
		switch {
		case isReserved(t, "fi"):
			return ic, nil
		case isReserved(t, "else"):
			return p.elseBranch(ic)
		case !isReserved(t, "elif"):
			return nil, p.unexpected(t)
		}
	}
}

// condBranch parses `cond then body` of an if or elif.
func (p *Parser) condBranch() (*CondBranch, error) {
	cond, err := p.requiredList(reservedStop("then"))
	if err != nil {
		return nil, err
	}
	if err := p.expectReserved("then"); err != nil {
		return nil, err
	}
	body, err := p.requiredList(reservedStop("elif", "else", "fi"))
	if err != nil {
		return nil, err
	}
	return &CondBranch{Cond: cond, Body: body}, nil
}

// elseBranch parses the rest of else … fi.
func (p *Parser) elseBranch(ic *IfClause) (Compound, error) {
	body, err := p.requiredList(reservedStop("fi"))
	if err != nil {
		return nil, err
	}
	ic.Else = body
	return ic, p.expectReserved("fi")
}

// loopClause parses the rest of while/until cond; do body; done.
func (p *Parser) loopClause(until bool) (Compound, error) {
	cond, err := p.requiredList(reservedStop("do"))
	if err != nil {
		return nil, err
	}
	if err := p.expectReserved("do"); err != nil {
		return nil, err
	}
	body, err := p.doneBody()
	if err != nil {
		return nil, err
	}
	return &LoopClause{Until: until, Cond: cond, Body: body}, nil
}

// doneBody parses a loop body up to and including done.
func (p *Parser) doneBody() ([]*Stmt, error) {
	body, err := p.requiredList(reservedStop("done"))
	if err != nil {
		return nil, err
	}
	return body, p.expectReserved("done")
}

// forClause parses the rest of for name [in words]; do body; done.
func (p *Parser) forClause() (Compound, error) {
	name, err := p.next()
	if err != nil {
		return nil, err
	}
	if !name.isLit || !isName(name.lit) {
		return nil, p.unexpected(name)
	}
	fc := &ForClause{Var: name.lit}
	if err := p.forItems(fc); err != nil {
		return nil, err
	}
	if err := p.expectReserved("do"); err != nil {
		return nil, err
	}
	fc.Body, err = p.doneBody()
	return fc, err
}

// forItems parses what lies between the name and do: nothing, a ;, or
// `in` and the words up to a ; or newline.
func (p *Parser) forItems(fc *ForClause) error {
	t, err := p.peek()
	if err != nil {
		return err
	}
	if isOp(t, ";") {
		p.tok = nil
		return p.skipNewlines()
	}
	if err := p.skipNewlines(); err != nil {
		return err
	}
	if t, err = p.peek(); err != nil || !isReserved(t, "in") {
		return err
	}
	p.tok = nil
	fc.InList = true
	return p.wordList(fc)
}

// wordList reads the words after `in` and the separator ending them.
func (p *Parser) wordList(fc *ForClause) error {
	for {
		t, err := p.next()
		if err != nil {
			return err
		}
		switch {
		case t.kind == tokWord || t.kind == tokIONumber:
			fc.Items = append(fc.Items, t.word)
		case isOp(t, ";") || t.kind == tokNewline:
			return p.skipNewlines()
		default:
			return p.unexpected(t)
		}
	}
}

// caseClause parses the rest of case word in items esac.
func (p *Parser) caseClause() (Compound, error) {
	t, err := p.next()
	if err != nil {
		return nil, err
	}
	if t.kind != tokWord && t.kind != tokIONumber {
		return nil, p.unexpected(t)
	}
	cc := &CaseClause{Word: t.word}
	if err := p.skipNewlines(); err != nil {
		return nil, err
	}
	if err := p.expectReserved("in"); err != nil {
		return nil, err
	}
	return cc, p.caseItems(cc)
}

// caseItems parses items up to and including esac.
func (p *Parser) caseItems(cc *CaseClause) error {
	for {
		if err := p.skipNewlines(); err != nil {
			return err
		}
		t, err := p.peek()
		if err != nil {
			return err
		}
		if isReserved(t, "esac") {
			p.tok = nil
			return nil
		}
		item, err := p.caseItem()
		if err != nil {
			return err
		}
		cc.Items = append(cc.Items, item)
		if err := p.caseItemEnd(); err != nil {
			return err
		}
	}
}

// caseItemEnd consumes the ;; after an item; esac may stand in for it.
func (p *Parser) caseItemEnd() error {
	t, err := p.peek()
	switch {
	case err != nil:
		return err
	case isOp(t, ";;"):
		p.tok = nil
		return nil
	case isReserved(t, "esac"):
		return nil
	}
	return p.unexpected(t)
}

// caseItem parses [(] pattern [| pattern]… ) body.
func (p *Parser) caseItem() (*CaseItem, error) {
	if t, err := p.peek(); err != nil || isOp(t, "(") {
		if err != nil {
			return nil, err
		}
		p.tok = nil
	}
	item := &CaseItem{}
	if err := p.casePatterns(item); err != nil {
		return nil, err
	}
	body, err := p.list(func(t *token) bool { return isOp(t, ";;") || isReserved(t, "esac") })
	item.Body = body
	return item, err
}

// casePatterns reads patterns separated by | up to the closing ).
func (p *Parser) casePatterns(item *CaseItem) error {
	for {
		t, err := p.next()
		if err != nil {
			return err
		}
		if t.kind != tokWord && t.kind != tokIONumber {
			return p.unexpected(t)
		}
		item.Patterns = append(item.Patterns, t.word)
		if t, err = p.next(); err != nil || isOp(t, ")") {
			return err
		}
		if !isOp(t, "|") {
			return p.unexpected(t)
		}
	}
}
