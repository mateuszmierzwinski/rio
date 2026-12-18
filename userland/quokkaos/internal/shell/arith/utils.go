package arith

import (
	"strconv"
	"strings"
)

// power is x**y for y >= 0, by squaring, wrapping at 64 bits.
func power(x, y int64) int64 {
	result := int64(1)
	for ; y > 0; y >>= 1 {
		if y&1 == 1 {
			result *= x
		}
		x *= x
	}
	return result
}

// boolInt is 1 for true and 0 for false.
func boolInt(b bool) int64 {
	if b {
		return 1
	}
	return 0
}

// operandStart is where a unary chain's innermost operand begins — where
// bash points when an exponent is negative.
func operandStart(n node) int {
	for {
		u, ok := n.(*unaryNode)
		if !ok {
			return n.start()
		}
		n = u.x
	}
}

// parseNumber reads a constant: decimal, 0x hex, 0 octal or base#digits
// (bases 2 to 64). It returns an error message instead of an error so the
// caller can place it.
func parseNumber(text string) (int64, string) {
	base, digits := 10, text
	switch {
	case strings.Contains(text, "#"):
		b, rest, _ := strings.Cut(text, "#")
		n, err := strconv.Atoi(b)
		if err != nil || n < 2 || n > 64 {
			return 0, msgInvalidBase
		}
		base, digits = n, rest
	case strings.HasPrefix(text, "0x") || strings.HasPrefix(text, "0X"):
		base, digits = 16, text[2:]
	case len(text) > 1 && text[0] == '0':
		base, digits = 8, text[1:]
	}
	return parseDigits(digits, base)
}

// parseDigits accumulates digits in base, wrapping at 64 bits.
func parseDigits(digits string, base int) (int64, string) {
	var v uint64
	for i := 0; i < len(digits); i++ {
		d := digitValue(digits[i], base)
		if d < 0 || d >= base {
			return 0, msgBase
		}
		v = v*uint64(base) + uint64(d) // #nosec G115 -- d is in [0, 64)
	}
	return int64(v), "" // #nosec G115 -- wrapping is the shell's arithmetic
}

// digitValue is a digit's value: 0-9, then a-z, then A-Z (the same as a-z up
// to base 36), then @ and _; -1 for anything else.
func digitValue(c byte, base int) int {
	switch {
	case isDigit(c):
		return int(c - '0')
	case c >= 'a' && c <= 'z':
		return int(c-'a') + 10
	case c >= 'A' && c <= 'Z' && base <= 36:
		return int(c-'A') + 10
	case c >= 'A' && c <= 'Z':
		return int(c-'A') + 36
	case c == '@':
		return 62
	case c == '_':
		return 63
	}
	return -1
}
