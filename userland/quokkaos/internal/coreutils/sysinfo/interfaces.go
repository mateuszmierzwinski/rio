package sysinfo

// exprKeyword is one of expr's prefix keywords (+ length match substr
// index), applied once the parser has read it; eval is false in a branch
// | or & does not take, where errors such as division by zero are not
// raised.
type exprKeyword interface {
	apply(p *exprParser, eval bool) (exprValue, error)
}
