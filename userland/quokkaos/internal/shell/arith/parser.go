package arith

// binaryPrec is each binary operator's precedence; higher binds tighter.
var binaryPrec = map[string]int{
	"||": 1, "&&": 2, "|": 3, "^": 4, "&": 5, "==": 6, "!=": 6,
	"<": 7, ">": 7, "<=": 7, ">=": 7, "<<": 8, ">>": 8,
	"+": 9, "-": 9, "*": 10, "/": 10, "%": 10, "**": 11,
}

// assignOps maps each assignment operator to the binary operator it applies
// ("" for plain =).
var assignOps = map[string]string{
	"=": "", "+=": "+", "-=": "-", "*=": "*", "/=": "/", "%=": "%",
	"<<=": "<<", ">>=": ">>", "&=": "&", "^=": "^", "|=": "|",
}

// parser builds an expression tree from tokens by precedence climbing.
type parser struct {
	src  string
	toks []token
	i    int
}

// parse parses a whole expression; an empty one is nil.
func parse(src string) (node, error) {
	toks, err := lex(src)
	if err != nil {
		return nil, err
	}
	p := &parser{src: src, toks: toks}
	if p.peek().kind == tokEOF {
		return nil, nil
	}
	n, err := p.comma()
	if err == nil && p.peek().kind != tokEOF {
		err = p.fail(msgExpression, p.peek())
	}
	return n, err
}

func (p *parser) peek() token { return p.toks[p.i] }

func (p *parser) next() token {
	t := p.toks[p.i]
	if t.kind != tokEOF {
		p.i++
	}
	return t
}

// isOp reports whether the next token is the operator op.
func (p *parser) isOp(op string) bool {
	t := p.peek()
	return t.kind == tokOp && t.text == op
}

// fail is an error at token t; at the end of input it points at the last
// real token, which is what bash reports.
func (p *parser) fail(msg string, t token) error {
	pos := t.pos
	if t.kind == tokEOF && p.i > 0 {
		pos = p.toks[p.i-1].pos
	}
	return &Error{Msg: msg, Token: p.src[pos:]}
}

// comma is the lowest level: a, b, c.
func (p *parser) comma() (node, error) {
	x, err := p.assign()
	for err == nil && p.isOp(",") {
		p.next()
		var y node
		y, err = p.assign()
		x = &commaNode{x: x, y: y}
	}
	return x, err
}

// assign is name op= value, right-associative, or a conditional.
func (p *parser) assign() (node, error) {
	t := p.peek()
	if next := p.toks[min(p.i+1, len(p.toks)-1)]; t.kind == tokName && next.kind == tokOp {
		if op, ok := assignOps[next.text]; ok {
			p.next()
			p.next()
			y, err := p.assign()
			return &assignNode{name: t.text, op: op, y: y, pos: t.pos}, err
		}
	}
	x, err := p.ternary()
	if t := p.peek(); err == nil && t.kind == tokOp {
		if _, isAssign := assignOps[t.text]; isAssign {
			return nil, p.fail(msgNotVariable, t)
		}
	}
	return x, err
}

// ternary is c ? t : f.
func (p *parser) ternary() (node, error) {
	c, err := p.binary(1)
	if err != nil || !p.isOp("?") {
		return c, err
	}
	p.next()
	t, err := p.assign()
	if err != nil {
		return nil, err
	}
	if !p.isOp(":") {
		return nil, p.fail(msgColon, p.peek())
	}
	p.next()
	f, err := p.assign()
	return &condNode{c: c, t: t, f: f}, err
}

// binary parses operators of at least minPrec; ** is right-associative.
func (p *parser) binary(minPrec int) (node, error) {
	x, err := p.unary()
	for err == nil {
		t := p.peek()
		prec, ok := binaryPrec[t.text]
		if t.kind != tokOp || !ok || prec < minPrec {
			break
		}
		p.next()
		next := prec + 1
		if t.text == "**" {
			next = prec
		}
		var y node
		y, err = p.binary(next)
		x = &binaryNode{op: t.text, x: x, y: y}
	}
	return x, err
}

// unary is a prefix operator or ++/-- before a variable.
func (p *parser) unary() (node, error) {
	t := p.peek()
	if t.kind != tokOp {
		return p.postfix()
	}
	switch t.text {
	case "!", "~", "-", "+":
		p.next()
		x, err := p.unary()
		return &unaryNode{op: t.text, x: x, pos: t.pos}, err
	case "++", "--":
		p.next()
		name := p.next()
		if name.kind != tokName {
			return nil, p.fail(msgOperand, name)
		}
		return &stepNode{name: name.text, delta: stepDelta(t.text), pos: t.pos}, nil
	}
	return p.postfix()
}

// postfix is a primary, or a variable followed by ++ or --.
func (p *parser) postfix() (node, error) {
	x, err := p.primary()
	if v, ok := x.(*nameNode); ok && (p.isOp("++") || p.isOp("--")) {
		return &stepNode{name: v.name, delta: stepDelta(p.next().text), post: true, pos: v.pos}, nil
	}
	return x, err
}

// primary is a number, a variable or a parenthesised expression.
func (p *parser) primary() (node, error) {
	t := p.next()
	switch {
	case t.kind == tokNum:
		v, msg := parseNumber(t.text)
		if msg != "" {
			return nil, &Error{Msg: msg, Token: p.src[t.pos:]}
		}
		return &numNode{val: v, pos: t.pos}, nil
	case t.kind == tokName:
		return &nameNode{name: t.text, pos: t.pos}, nil
	case t.kind == tokOp && t.text == "(":
		return p.parenthesised(t.pos)
	}
	return nil, p.fail(msgOperand, t)
}

// parenthesised is the inside of ( … ) and its closing parenthesis.
func (p *parser) parenthesised(pos int) (node, error) {
	x, err := p.comma()
	if err != nil {
		return nil, err
	}
	if !p.isOp(")") {
		return nil, p.fail(msgParen, p.peek())
	}
	p.next()
	return &groupNode{x: x, pos: pos}, nil
}

// stepDelta is +1 for ++ and -1 for --.
func stepDelta(op string) int64 {
	if op == "++" {
		return 1
	}
	return -1
}
