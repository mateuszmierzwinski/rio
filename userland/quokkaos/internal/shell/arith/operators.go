package arith

// binaryOps is every non-short-circuit binary operator by its lexeme. Shifts
// take their count modulo 64, as the hardware does, rather than panicking on
// a negative one; everything wraps at 64 bits. Division by zero is refused
// before an operator is applied.
var binaryOps = map[string]binaryOp{
	"+": addOp{}, "-": subOp{}, "*": mulOp{}, "/": divOp{}, "%": modOp{}, "**": powOp{},
	"<<": shlOp{}, ">>": shrOp{}, "&": andOp{}, "|": orOp{}, "^": xorOp{},
	"==": eqOp{}, "!=": neOp{}, "<": ltOp{}, ">": gtOp{}, "<=": leOp{}, ">=": geOp{},
}

type (
	addOp struct{}
	subOp struct{}
	mulOp struct{}
	divOp struct{}
	modOp struct{}
	powOp struct{}
	shlOp struct{}
	shrOp struct{}
	andOp struct{}
	orOp  struct{}
	xorOp struct{}
	eqOp  struct{}
	neOp  struct{}
	ltOp  struct{}
	gtOp  struct{}
	leOp  struct{}
	geOp  struct{}
)

func (addOp) apply(x, y int64) int64 { return x + y }
func (subOp) apply(x, y int64) int64 { return x - y }
func (mulOp) apply(x, y int64) int64 { return x * y }
func (divOp) apply(x, y int64) int64 { return x / y }
func (modOp) apply(x, y int64) int64 { return x % y }
func (powOp) apply(x, y int64) int64 { return power(x, y) }
func (shlOp) apply(x, y int64) int64 { return x << uint64(y&63) }
func (shrOp) apply(x, y int64) int64 { return x >> uint64(y&63) }
func (andOp) apply(x, y int64) int64 { return x & y }
func (orOp) apply(x, y int64) int64  { return x | y }
func (xorOp) apply(x, y int64) int64 { return x ^ y }
func (eqOp) apply(x, y int64) int64  { return boolInt(x == y) }
func (neOp) apply(x, y int64) int64  { return boolInt(x != y) }
func (ltOp) apply(x, y int64) int64  { return boolInt(x < y) }
func (gtOp) apply(x, y int64) int64  { return boolInt(x > y) }
func (leOp) apply(x, y int64) int64  { return boolInt(x <= y) }
func (geOp) apply(x, y int64) int64  { return boolInt(x >= y) }

// compute applies a non-short-circuit binary operator (0 for an unknown one,
// which the parser never produces).
func compute(op string, x, y int64) int64 {
	if o, ok := binaryOps[op]; ok {
		return o.apply(x, y)
	}
	return 0
}
