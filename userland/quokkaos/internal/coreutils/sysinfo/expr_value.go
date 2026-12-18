package sysinfo

import "math/big"

// intValue is an integer value.
func intValue(n int64) exprValue { return exprValue{num: big.NewInt(n)} }

// stringValue is a string value (which may still read as an integer).
func stringValue(s string) exprValue { return exprValue{str: s} }

// boolValue is 1 or 0.
func boolValue(b bool) exprValue {
	if b {
		return intValue(1)
	}
	return intValue(0)
}

// orZero is v, or 0 when v is null: | 's result when both sides are.
func orZero(v exprValue) exprValue {
	if v.isNull() {
		return intValue(0)
	}
	return v
}

// String is the value as expr prints it.
func (v exprValue) String() string {
	if v.num != nil {
		return v.num.String()
	}
	return v.str
}

// integer is the value as an integer, when it is one or reads as one.
func (v exprValue) integer() (*big.Int, bool) {
	if v.num != nil {
		return v.num, true
	}
	if !looksLikeInteger(v.str) {
		return nil, false
	}
	return new(big.Int).SetString(v.str, 10)
}

// isNull reports whether the value is expr's false: an empty string, or
// zero (also written "-0" or "00").
func (v exprValue) isNull() bool {
	if v.num != nil {
		return v.num.Sign() == 0
	}
	return isNullString(v.str)
}

// holds reports whether the comparison is true for cmp, the sign of the
// left side compared with the right.
func (op compareOp) holds(cmp int) bool {
	switch {
	case cmp < 0:
		return op.less
	case cmp > 0:
		return op.greater
	}
	return op.equal
}
