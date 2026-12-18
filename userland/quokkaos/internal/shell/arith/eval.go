package arith

import (
	"strconv"
	"strings"
)

// maxDepth bounds how far a variable's value may name another variable
// whose value is evaluated in turn (bash stops at 1024; nothing real nests
// past a handful).
const maxDepth = 128

// Eval evaluates an arithmetic expression. An empty expression is 0.
func Eval(expr string, vars Vars) (int64, error) {
	return evalDepth(expr, vars, 0)
}

// evalDepth evaluates expr as the depth-th nested variable value.
func evalDepth(expr string, vars Vars, depth int) (int64, error) {
	n, err := parse(expr)
	if err != nil || n == nil {
		return 0, err
	}
	e := &evaluator{src: expr, vars: vars, depth: depth}
	return e.eval(n)
}

// evaluator walks one parsed expression.
type evaluator struct {
	src   string
	vars  Vars
	depth int
}

// eval computes a node's value; each node kind evaluates itself, and only
// the branches taken are evaluated.
func (e *evaluator) eval(n node) (int64, error) { return n.eval(e) }

func (n *numNode) eval(*evaluator) (int64, error)      { return n.val, nil }
func (n *nameNode) eval(e *evaluator) (int64, error)   { return e.read(n.name) }
func (n *unaryNode) eval(e *evaluator) (int64, error)  { return e.unary(n) }
func (n *binaryNode) eval(e *evaluator) (int64, error) { return e.binary(n) }
func (n *assignNode) eval(e *evaluator) (int64, error) { return e.assign(n) }
func (n *stepNode) eval(e *evaluator) (int64, error)   { return e.step(n) }
func (n *condNode) eval(e *evaluator) (int64, error)   { return e.cond(n) }
func (n *groupNode) eval(e *evaluator) (int64, error)  { return e.eval(n.x) }

// eval of a comma expression evaluates x for its effects, then is y.
func (n *commaNode) eval(e *evaluator) (int64, error) {
	if _, err := e.eval(n.x); err != nil {
		return 0, err
	}
	return e.eval(n.y)
}

// read is a variable's value, itself evaluated as an expression.
func (e *evaluator) read(name string) (int64, error) {
	s, err := e.vars.Get(name)
	if err != nil {
		return 0, err
	}
	s = strings.TrimSpace(s)
	if s == "" {
		return 0, nil
	}
	if v, err := strconv.ParseInt(s, 10, 64); err == nil && (s[0] != '0' || s == "0") {
		return v, nil
	}
	if e.depth >= maxDepth {
		return 0, &Error{Msg: msgRecursion, Token: name}
	}
	return evalDepth(s, e.vars, e.depth+1)
}

// unary applies ! ~ - or +.
func (e *evaluator) unary(n *unaryNode) (int64, error) {
	x, err := e.eval(n.x)
	switch n.op {
	case "!":
		return boolInt(x == 0), err
	case "~":
		return ^x, err
	case "-":
		return -x, err
	}
	return x, err
}

// binary applies an infix operator; && and || short-circuit.
func (e *evaluator) binary(n *binaryNode) (int64, error) {
	x, err := e.eval(n.x)
	if err != nil {
		return 0, err
	}
	if n.op == "&&" && x == 0 || n.op == "||" && x != 0 {
		return boolInt(n.op == "||"), nil
	}
	y, err := e.eval(n.y)
	if err != nil {
		return 0, err
	}
	return e.apply(n.op, x, y, n.y)
}

// apply computes x op y; yNode places the error of a bad divisor or exponent.
func (e *evaluator) apply(op string, x, y int64, yNode node) (int64, error) {
	switch op {
	case "/", "%":
		if y == 0 {
			return 0, &Error{Msg: msgDivZero, Token: e.src[yNode.start():]}
		}
	case "**":
		if y < 0 {
			return 0, &Error{Msg: msgExponent, Token: e.src[operandStart(yNode):]}
		}
	case "&&", "||":
		return boolInt(y != 0), nil
	}
	return compute(op, x, y), nil
}

// assign evaluates the value, combines it with the old one for op=, and stores it.
func (e *evaluator) assign(n *assignNode) (int64, error) {
	y, err := e.eval(n.y)
	if err != nil {
		return 0, err
	}
	if n.op != "" {
		x, err := e.read(n.name)
		if err != nil {
			return 0, err
		}
		if y, err = e.apply(n.op, x, y, n.y); err != nil {
			return 0, err
		}
	}
	return y, e.vars.Set(n.name, strconv.FormatInt(y, 10))
}

// step is ++ or --, returning the value before (post) or after it.
func (e *evaluator) step(n *stepNode) (int64, error) {
	x, err := e.read(n.name)
	if err != nil {
		return 0, err
	}
	if err := e.vars.Set(n.name, strconv.FormatInt(x+n.delta, 10)); err != nil {
		return 0, err
	}
	if n.post {
		return x, nil
	}
	return x + n.delta, nil
}

// cond evaluates c, then only the branch it selects.
func (e *evaluator) cond(n *condNode) (int64, error) {
	c, err := e.eval(n.c)
	if err != nil {
		return 0, err
	}
	if c != 0 {
		return e.eval(n.t)
	}
	return e.eval(n.f)
}
