package arith

// tokenKind is what a token is.
type tokenKind int

const (
	tokEOF tokenKind = iota
	tokNum
	tokName
	tokOp
)

// token is one lexeme and where it starts in the expression.
type token struct {
	kind tokenKind
	text string
	pos  int
}

// node is a parsed expression: where it starts, and how it evaluates.
type node interface {
	start() int
	eval(e *evaluator) (int64, error)
}

// numNode is a constant.
type numNode struct {
	val int64
	pos int
}

// nameNode is a variable read.
type nameNode struct {
	name string
	pos  int
}

// unaryNode is a prefix operator: ! ~ - +.
type unaryNode struct {
	op  string
	x   node
	pos int
}

// binaryNode is an infix operator, including the short-circuiting && and ||.
type binaryNode struct {
	op   string
	x, y node
}

// assignNode is `name op= value` (op is "" for plain =).
type assignNode struct {
	name string
	op   string
	y    node
	pos  int
}

// stepNode is ++ or -- on a variable, before or after it is read.
type stepNode struct {
	name  string
	delta int64
	post  bool
	pos   int
}

// condNode is c ? t : f.
type condNode struct{ c, t, f node }

// groupNode is ( x ): x, but placed at its opening parenthesis.
type groupNode struct {
	x   node
	pos int
}

// commaNode evaluates x, then y, and is y.
type commaNode struct{ x, y node }

func (n *numNode) start() int    { return n.pos }
func (n *nameNode) start() int   { return n.pos }
func (n *unaryNode) start() int  { return n.pos }
func (n *binaryNode) start() int { return n.x.start() }
func (n *assignNode) start() int { return n.pos }
func (n *stepNode) start() int   { return n.pos }
func (n *condNode) start() int   { return n.c.start() }
func (n *commaNode) start() int  { return n.x.start() }
func (n *groupNode) start() int  { return n.pos }
