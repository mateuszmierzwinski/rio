package syntax

import (
	"io"
	"strconv"
)

// redirOps maps each redirection operator token to its RedirOp.
var redirOps = map[string]RedirOp{
	"<": RedirIn, ">": RedirOut, ">>": RedirAppend, ">|": RedirClobber, "<>": RedirReadWrite,
	"<&": RedirDupIn, ">&": RedirDupOut, "<<": RedirHereDoc, "<<-": RedirHereDocTab,
}

// maxFd is the highest file descriptor a redirection may name.
const maxFd = 255

// Parse parses all of src.
func Parse(src string, cfg Config) ([]*Stmt, error) {
	return NewParser(src, cfg).parseAll()
}

// parseAll parses statements to the end of the source.
func (p *Parser) parseAll() ([]*Stmt, error) {
	var all []*Stmt
	for {
		stmts, err := p.Next()
		if err == io.EOF {
			return all, nil
		}
		if err != nil {
			return nil, err
		}
		all = append(all, stmts...)
	}
}

// Next parses the next complete command — the statements up to the end of
// a line — so a script runs line by line and a syntax error further down
// does not stop the lines before it. At the end of the source it returns
// io.EOF.
func (p *Parser) Next() ([]*Stmt, error) {
	if err := p.skipNewlines(); err != nil {
		return nil, err
	}
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	if t.kind == tokEOF {
		return nil, io.EOF
	}
	return p.completeCommand()
}

// completeCommand parses and-or lists separated by ; or & up to a newline.
func (p *Parser) completeCommand() ([]*Stmt, error) {
	var stmts []*Stmt
	for {
		st, err := p.andOr()
		if err != nil {
			return nil, err
		}
		stmts = append(stmts, st)
		t, err := p.next()
		if err != nil {
			return nil, err
		}
		if done, err := p.afterCommand(st, t); done || err != nil {
			return stmts, err
		}
	}
}

// afterCommand handles the token after a statement of a complete command:
// a newline or the end finishes it, ; or & continues it unless the line
// ends there.
func (p *Parser) afterCommand(st *Stmt, t *token) (bool, error) {
	switch {
	case t.kind == tokNewline || t.kind == tokEOF:
		return true, nil
	case isOp(t, ";") || isOp(t, "&"):
		st.Background = t.op == "&"
		next, err := p.peek()
		if err != nil {
			return true, err
		}
		if next.kind == tokNewline || next.kind == tokEOF {
			_, err = p.next()
			return true, err
		}
		return false, nil
	}
	return true, p.unexpected(t)
}

// list parses statements until stop accepts the next token (which it
// leaves), or until a statement has no separator after it.
func (p *Parser) list(stop func(*token) bool) ([]*Stmt, error) {
	if err := p.skipNewlines(); err != nil {
		return nil, err
	}
	var stmts []*Stmt
	for {
		t, err := p.peek()
		if err != nil || t.kind == tokEOF || stop(t) {
			return stmts, err
		}
		st, err := p.andOr()
		if err != nil {
			return nil, err
		}
		stmts = append(stmts, st)
		if more, err := p.separator(st); !more || err != nil {
			return stmts, err
		}
	}
}

// requiredList is a list that must hold at least one statement.
func (p *Parser) requiredList(stop func(*token) bool) ([]*Stmt, error) {
	stmts, err := p.list(stop)
	if err == nil && len(stmts) == 0 {
		t, perr := p.peek()
		if perr != nil {
			return nil, perr
		}
		return nil, p.unexpected(t)
	}
	return stmts, err
}

// separator consumes ; & or newlines after a statement; false when there
// was none.
func (p *Parser) separator(st *Stmt) (bool, error) {
	t, err := p.peek()
	if err != nil {
		return false, err
	}
	switch {
	case isOp(t, ";") || isOp(t, "&"):
		st.Background = t.op == "&"
		p.tok = nil
		return true, p.skipNewlines()
	case t.kind == tokNewline:
		return true, p.skipNewlines()
	}
	return false, nil
}

// skipNewlines consumes newline tokens.
func (p *Parser) skipNewlines() error {
	for {
		t, err := p.peek()
		if err != nil || t.kind != tokNewline {
			return err
		}
		p.tok = nil
	}
}

// andOr parses pipelines joined by && and ||.
func (p *Parser) andOr() (*Stmt, error) {
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	st := &Stmt{AndOr: &AndOr{}, Line: t.line}
	for {
		pl, err := p.pipeline()
		if err != nil {
			return nil, err
		}
		st.AndOr.Pipelines = append(st.AndOr.Pipelines, pl)
		t, err := p.peek()
		if err != nil || !isOp(t, "&&") && !isOp(t, "||") {
			return st, err
		}
		st.AndOr.Ops = append(st.AndOr.Ops, t.op)
		p.tok = nil
		if err := p.skipNewlines(); err != nil {
			return nil, err
		}
	}
}

// pipeline parses [!] command | command ….
func (p *Parser) pipeline() (*Pipeline, error) {
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	pl := &Pipeline{Line: t.line}
	if isReserved(t, "!") {
		pl.Negated = true
		p.tok = nil
	}
	for {
		cmd, err := p.command()
		if err != nil {
			return nil, err
		}
		pl.Cmds = append(pl.Cmds, cmd)
		t, err := p.peek()
		if err != nil || !isOp(t, "|") {
			return pl, err
		}
		p.tok = nil
		if err := p.skipNewlines(); err != nil {
			return nil, err
		}
	}
}

// command parses a compound command, a function definition or a simple
// command.
func (p *Parser) command() (Command, error) {
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	if isCompoundStart(t) {
		return p.compoundCommand()
	}
	if t.isLit && closingWords[t.lit] {
		return nil, p.unexpected(t)
	}
	return p.simple()
}

// simple parses assignments, words and redirections; a name followed by ()
// turns it into a function definition.
func (p *Parser) simple() (Command, error) {
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	sc := &SimpleCommand{Line: t.line}
	for {
		t, err := p.peek()
		if err != nil {
			return nil, err
		}
		switch {
		case t.kind == tokIONumber || t.kind == tokOp && isRedirOp(t.op):
			err = p.addRedirect(&sc.Redirs)
		case t.kind == tokWord:
			p.tok = nil
			if fn, err := p.simpleWord(sc, t); fn != nil || err != nil {
				return fn, err
			}
		default:
			return p.finishSimple(sc, t)
		}
		if err != nil {
			return nil, err
		}
	}
}

// simpleWord adds a word to a simple command, as an assignment while no
// command word has been seen. A lone name followed by ( starts a function.
func (p *Parser) simpleWord(sc *SimpleCommand, t *token) (Command, error) {
	if len(sc.Args) == 0 {
		if a := assignment(t.word); a != nil {
			sc.Assigns = append(sc.Assigns, a)
			return nil, nil
		}
	}
	sc.Args = append(sc.Args, t.word)
	next, err := p.peek()
	if err != nil || !isOp(next, "(") || len(sc.Args) != 1 || len(sc.Assigns) != 0 || len(sc.Redirs) != 0 {
		return nil, err
	}
	return p.funcDecl(t)
}

// finishSimple ends a simple command at token t; an empty one is an error.
func (p *Parser) finishSimple(sc *SimpleCommand, t *token) (Command, error) {
	if len(sc.Assigns) == 0 && len(sc.Args) == 0 && len(sc.Redirs) == 0 {
		return nil, p.unexpected(t)
	}
	return sc, nil
}

// funcDecl parses the rest of name() compound-command.
func (p *Parser) funcDecl(name *token) (Command, error) {
	if !name.isLit {
		return nil, p.errorf(name.line, msgBadName, name.raw)
	}
	p.tok = nil
	if err := p.expectOp(")"); err != nil {
		return nil, err
	}
	if err := p.skipNewlines(); err != nil {
		return nil, err
	}
	t, err := p.peek()
	if err != nil {
		return nil, err
	}
	if !isCompoundStart(t) {
		return nil, p.unexpected(t)
	}
	body, err := p.compoundCommand()
	if err != nil {
		return nil, err
	}
	return &FuncDecl{Name: name.lit, Body: body, Line: name.line}, nil
}

// addRedirect parses one redirection and appends it.
func (p *Parser) addRedirect(redirs *[]*Redirect) error {
	r, err := p.redirect()
	if err == nil {
		*redirs = append(*redirs, r)
	}
	return err
}

// redirect parses [n]op word.
func (p *Parser) redirect() (*Redirect, error) {
	t, err := p.next()
	if err != nil {
		return nil, err
	}
	r := &Redirect{Fd: -1, Line: t.line}
	if t.kind == tokIONumber {
		if r.Fd, err = strconv.Atoi(t.lit); err != nil || r.Fd > maxFd {
			return nil, p.errorf(t.line, msgFdOutOfRange, t.lit)
		}
		if t, err = p.next(); err != nil {
			return nil, err
		}
	}
	if r.Op, err = p.redirOperator(t); err != nil {
		return nil, err
	}
	if r.Target, err = p.redirTarget(); err != nil {
		return nil, err
	}
	if r.Op == RedirHereDoc || r.Op == RedirHereDocTab {
		p.addHereDoc(r)
	}
	return r, nil
}

// redirOperator is the RedirOp of token t, which must be one.
func (p *Parser) redirOperator(t *token) (RedirOp, error) {
	op, ok := redirOps[t.op]
	if t.kind != tokOp || !ok {
		return 0, p.unexpected(t)
	}
	return op, nil
}

// redirTarget is the word after a redirection operator.
func (p *Parser) redirTarget() (*Word, error) {
	t, err := p.next()
	if err != nil {
		return nil, err
	}
	if t.kind != tokWord && t.kind != tokIONumber {
		return nil, p.unexpected(t)
	}
	return t.word, nil
}

// redirects parses the redirections after a compound command.
func (p *Parser) redirects() ([]*Redirect, error) {
	var redirs []*Redirect
	for {
		t, err := p.peek()
		if err != nil || t.kind != tokIONumber && (t.kind != tokOp || !isRedirOp(t.op)) {
			return redirs, err
		}
		if err := p.addRedirect(&redirs); err != nil {
			return nil, err
		}
	}
}

// expectOp consumes the operator op or fails.
func (p *Parser) expectOp(op string) error {
	t, err := p.next()
	if err != nil {
		return err
	}
	if !isOp(t, op) {
		return p.unexpected(t)
	}
	return nil
}

// expectReserved consumes the reserved word w or fails.
func (p *Parser) expectReserved(w string) error {
	t, err := p.next()
	if err != nil {
		return err
	}
	if !isReserved(t, w) {
		return p.unexpected(t)
	}
	return nil
}

// unexpected is the error for token t where it cannot be. At the end of the
// input it names the innermost open construct, as bash does, and is
// incomplete.
func (p *Parser) unexpected(t *token) error {
	if t.kind == tokEOF {
		return p.eofError(t.line)
	}
	return &Error{Line: t.line, Msg: sprintf(msgUnexpected, t.raw), Source: sourceLine(p.src, t.line-max(p.cfg.Line, 1)+1)}
}

// eofError is the error for input that ended inside a construct.
func (p *Parser) eofError(line int) error {
	e := &Error{Line: line, Msg: msgEOF, Incomplete: true}
	if n := len(p.open); n > 0 {
		top := p.open[n-1]
		e.Msg = sprintf(msgEOFIn, top.word, top.line)
		if top.word == ")" {
			e.Msg = unterminated(')')
		}
	}
	return e
}
