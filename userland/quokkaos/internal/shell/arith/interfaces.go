// Package arith evaluates the shell's arithmetic expansion, `$((…))`: signed
// 64-bit integers that wrap, C's operators and precedence (plus `**`), and
// variables named without `$`, whose values are themselves evaluated as
// expressions — to a bounded depth, so `x=x` cannot recurse forever.
//
// The expression arrives after parameter expansion and command substitution;
// this package sees only text. Error messages follow bash's wording, which is
// the reference the shell's corpus is checked against.
package arith

// Vars is where an expression reads and assigns its variables.
type Vars interface {
	// Get is a variable's value; an error (an unset variable under set -u)
	// ends the evaluation.
	Get(name string) (string, error)
	// Set assigns a variable; an error (a readonly one) ends the evaluation.
	Set(name, value string) error
}

// binaryOp is one binary operator's arithmetic.
type binaryOp interface {
	apply(x, y int64) int64
}
