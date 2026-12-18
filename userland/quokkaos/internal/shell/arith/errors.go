package arith

import "fmt"

// Error is an expression that cannot be evaluated. Token is the text from
// where the problem was found to the end of the expression, as bash reports
// it.
type Error struct {
	Msg   string
	Token string
}

func (e *Error) Error() string {
	return fmt.Sprintf("%s (error token is \"%s\")", e.Msg, e.Token)
}

// The messages, in bash's words.
const (
	msgOperand     = "arithmetic syntax error: operand expected"
	msgExpression  = "arithmetic syntax error in expression"
	msgOperator    = "arithmetic syntax error: invalid arithmetic operator"
	msgDivZero     = "division by 0"
	msgBase        = "value too great for base"
	msgInvalidBase = "invalid arithmetic base"
	msgNotVariable = "attempted assignment to non-variable"
	msgExponent    = "exponent less than 0"
	msgColon       = "`:' expected for conditional expression"
	msgParen       = "missing `)'"
	msgRecursion   = "expression recursion level exceeded"
)
