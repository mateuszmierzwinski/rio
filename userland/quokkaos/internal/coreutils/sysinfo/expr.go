package sysinfo

import (
	"context"
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// maxExprDepth bounds how deeply parentheses and keywords may nest, so a
// hostile expression cannot exhaust the stack; deeper is status 3.
const maxExprDepth = 2000

// compareOps are expr's comparisons.
var compareOps = map[string]compareOp{
	"=": {equal: true}, "==": {equal: true}, "!=": {less: true, greater: true},
	"<": {less: true}, "<=": {less: true, equal: true}, ">": {greater: true}, ">=": {greater: true, equal: true},
}

// exprKeywords are expr's prefix keywords.
var exprKeywords = map[string]exprKeyword{
	"+": plusKeyword{}, "length": lengthKeyword{}, "match": matchKeyword{},
	"substr": substrKeyword{}, "index": indexKeyword{},
}

// exprTool evaluates an expression, as GNU expr: | & (with their short
// circuits), comparisons (numeric when both sides are integers), + - * / %
// on integers of any size, STRING : REGEX (an anchored BRE: the \(…\)
// group's text, or the length matched), match, substr, index, length,
// + TOKEN and parentheses. The status is 0 when the result is neither
// empty nor 0, 1 when it is, 2 for an invalid expression and 3 for any
// other error.
type exprTool struct{}

func (exprTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	if len(args) > 0 && args[0] == "--" {
		args = args[1:]
	}
	if len(args) == 0 {
		return usageFail(env, "expr", "missing operand", 2)
	}
	v, err := evaluateExpr(args)
	if err != nil {
		var ee *exprError
		if errors.As(err, &ee) {
			coreutils.Report(env, "expr", ee)
			return ee.status
		}
		coreutils.Report(env, "expr", err)
		return 3
	}
	if st := emit(env, "expr", v.String()+"\n"); st != 0 {
		return 3
	}
	if v.isNull() {
		return 1
	}
	return 0
}

// evaluateExpr is the value of the whole expression; every argument must
// be part of it.
func evaluateExpr(args []string) (exprValue, error) {
	p := &exprParser{args: args}
	v, err := p.parseOr(true)
	if err == nil && p.pos < len(args) {
		err = syntaxError("syntax error: unexpected argument " + coreutils.QuoteAlways(args[p.pos]))
	}
	return v, err
}

// peek is the argument at pos, "" past the end; ok is false there.
func (p *exprParser) peek() (string, bool) {
	if p.pos >= len(p.args) {
		return "", false
	}
	return p.args[p.pos], true
}

// accept moves past the argument at pos when it is one of ops.
func (p *exprParser) accept(ops ...string) (string, bool) {
	tok, ok := p.peek()
	if !ok {
		return "", false
	}
	for _, op := range ops {
		if tok == op {
			p.pos++
			return op, true
		}
	}
	return "", false
}

// parseOr is a | b: a when it is neither empty nor 0, else b, else 0. b
// is evaluated only when a is null.
func (p *exprParser) parseOr(eval bool) (exprValue, error) {
	l, err := p.parseAnd(eval)
	for err == nil {
		if _, ok := p.accept("|"); !ok {
			break
		}
		var r exprValue
		r, err = p.parseAnd(eval && l.isNull())
		if l.isNull() {
			l = orZero(r)
		}
	}
	return l, err
}

// parseAnd is a & b: a when neither is null, else 0. b is evaluated only
// when a is not null.
func (p *exprParser) parseAnd(eval bool) (exprValue, error) {
	l, err := p.parseCompare(eval)
	for err == nil {
		if _, ok := p.accept("&"); !ok {
			break
		}
		var r exprValue
		r, err = p.parseCompare(eval && !l.isNull())
		if l.isNull() || r.isNull() {
			l = intValue(0)
		}
	}
	return l, err
}

// parseCompare is a comparison: 1 when it holds, 0 when not.
func (p *exprParser) parseCompare(eval bool) (exprValue, error) {
	l, err := p.parseSum(eval)
	for err == nil {
		tok, _ := p.peek()
		op, ok := compareOps[tok]
		if !ok {
			break
		}
		p.pos++
		var r exprValue
		if r, err = p.parseSum(eval); err == nil {
			l = boolValue(op.holds(compareValues(l, r)))
		}
	}
	return l, err
}

// parseSum is + and -.
func (p *exprParser) parseSum(eval bool) (exprValue, error) {
	return p.parseArith(eval, p.parseProduct, "+", "-")
}

// parseProduct is *, / and %.
func (p *exprParser) parseProduct(eval bool) (exprValue, error) {
	return p.parseArith(eval, p.parseColon, "*", "/", "%")
}

// parseArith is a left-associative chain of the arithmetic ops, whose
// operands operand parses.
func (p *exprParser) parseArith(eval bool, operand func(bool) (exprValue, error), ops ...string) (exprValue, error) {
	l, err := operand(eval)
	for err == nil {
		op, ok := p.accept(ops...)
		if !ok {
			break
		}
		var r exprValue
		if r, err = operand(eval); err == nil && eval {
			l, err = arithmetic(op, l, r)
		}
	}
	return l, err
}

// parseColon is STRING : REGEX.
func (p *exprParser) parseColon(eval bool) (exprValue, error) {
	l, err := p.parseUnary(eval)
	for err == nil {
		if _, ok := p.accept(":"); !ok {
			break
		}
		var r exprValue
		if r, err = p.parseUnary(eval); err == nil && eval {
			l, err = exprMatch(l.String(), r.String())
		}
	}
	return l, err
}

// parseUnary is a prefix keyword's expression or a primary one; it counts
// the nesting so a hostile expression is refused before the stack grows.
func (p *exprParser) parseUnary(eval bool) (exprValue, error) {
	if p.depth >= maxExprDepth {
		return exprValue{}, &exprError{msg: "expression nested too deeply", status: 3}
	}
	p.depth++
	defer func() { p.depth-- }()
	tok, ok := p.peek()
	if !ok {
		return exprValue{}, p.missingArgument()
	}
	if kw, isKeyword := exprKeywords[tok]; isKeyword {
		p.pos++
		return kw.apply(p, eval)
	}
	return p.parsePrimary(eval, tok)
}

// parsePrimary is ( EXPRESSION ) or a literal argument.
func (p *exprParser) parsePrimary(eval bool, tok string) (exprValue, error) {
	p.pos++
	switch tok {
	case ")":
		return exprValue{}, syntaxError("syntax error: unexpected ')'")
	case "(":
		v, err := p.parseOr(eval)
		if err != nil {
			return v, err
		}
		if next, ok := p.peek(); !ok || next != ")" {
			return v, p.expectingParen()
		}
		p.pos++
		return v, nil
	}
	return stringValue(tok), nil
}

// missingArgument is the error for an expression cut short.
func (p *exprParser) missingArgument() error {
	if p.pos == 0 {
		return syntaxError("missing operand")
	}
	return syntaxError("syntax error: missing argument after " + coreutils.QuoteAlways(p.args[p.pos-1]))
}

// expectingParen is the error for a ( never closed.
func (p *exprParser) expectingParen() error {
	if next, ok := p.peek(); ok {
		return syntaxError("syntax error: expecting ')' instead of " + coreutils.QuoteAlways(next))
	}
	return syntaxError("syntax error: expecting ')' after " + coreutils.QuoteAlways(p.args[p.pos-1]))
}

// arithmetic is l op r on integers: / truncates and % takes the dividend's
// sign, as C's do; a string or a zero divisor is an invalid expression.
func arithmetic(op string, l, r exprValue) (exprValue, error) {
	a, okA := l.integer()
	b, okB := r.integer()
	if !okA || !okB {
		return exprValue{}, syntaxError("non-integer argument")
	}
	if (op == "/" || op == "%") && b.Sign() == 0 {
		return exprValue{}, syntaxError("division by zero")
	}
	return exprValue{num: bigArith(op, a, b)}, nil
}
