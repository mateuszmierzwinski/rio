package printfmt

import (
	"fmt"
	"strings"
)

// shellSafe are the bytes a word may hold and still need no quoting.
const shellSafe = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_@%+=:,./-"

// namedControls are the control bytes $'…' writes by name.
var namedControls = map[byte]string{'\n': `\n`, '\t': `\t`, '\r': `\r`}

// parseCInt reads a number as C's strtol(…, 0) does for printf: optional
// blanks and sign, then hex (0x), octal (leading 0) or decimal; 'c gives the
// code of c. ok is false when bytes are left over, and the value is that
// of the valid prefix.
func parseCInt(s string) (int64, bool) {
	t := strings.TrimLeft(s, " \t\n")
	if t == "" {
		return 0, true
	}
	if t[0] == '\'' || t[0] == '"' {
		if len(t) < 2 {
			return 0, true
		}
		return int64(t[1]), true
	}
	neg := t[0] == '-'
	if t[0] == '-' || t[0] == '+' {
		t = t[1:]
	}
	v, ok := parseCDigits(t)
	if neg {
		v = -v
	}
	return v, ok
}

// parseCDigits reads unsigned hex, octal or decimal digits.
func parseCDigits(t string) (int64, bool) {
	base := uint64(10)
	switch {
	case strings.HasPrefix(t, "0x") || strings.HasPrefix(t, "0X"):
		base, t = 16, t[2:]
	case len(t) > 1 && t[0] == '0':
		base, t = 8, t[1:]
	}
	var v uint64
	i := 0
	for ; i < len(t) && digitValue(t[i]) < base; i++ {
		v = v*base + digitValue(t[i])
	}
	return int64(v), i == len(t) && (i > 0 || base == 8) // #nosec G115 -- wraps as strtoull does
}

// digitValue is a hex digit's value, 99 for anything else.
func digitValue(c byte) uint64 {
	switch {
	case c >= '0' && c <= '9':
		return uint64(c - '0')
	case c >= 'a' && c <= 'f':
		return uint64(c-'a') + 10
	case c >= 'A' && c <= 'F':
		return uint64(c-'A') + 10
	}
	return 99
}

// digitIn reports whether c is a digit of base 8 or 16.
func digitIn(c byte, base int) bool {
	if base == 8 {
		return c >= '0' && c <= '7'
	}
	return c >= '0' && c <= '9' || c >= 'a' && c <= 'f' || c >= 'A' && c <= 'F'
}

// spanOf is the longest prefix of s made of bytes in set.
func spanOf(s, set string) string {
	i := 0
	for i < len(s) && strings.IndexByte(set, s[i]) >= 0 {
		i++
	}
	return s[:i]
}

// clampWidth bounds a printf width or precision to ±maxPrintfWidth.
func clampWidth(v int64) int64 {
	return max(min(v, maxPrintfWidth), -maxPrintfWidth)
}

// shellQuote is s as one shell word: as it is when every byte is safe,
// $'…' when it holds a control character, '…' otherwise.
func shellQuote(s string) string {
	switch {
	case s == "":
		return "''"
	case spanOf(s, shellSafe) == s:
		return s
	case hasControl(s):
		return "$'" + ansiCEscape(s) + "'"
	}
	return "'" + strings.ReplaceAll(s, "'", `'\''`) + "'"
}

// hasControl reports whether s holds a control byte (below space, or DEL).
func hasControl(s string) bool {
	return strings.IndexFunc(s, func(r rune) bool { return r < ' ' || r == 0x7f }) >= 0
}

// ansiCEscape is s written for $'…': backslash, quote and control bytes
// escaped, \n \t \r by name and the rest as \xHH.
func ansiCEscape(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		c := s[i]
		switch {
		case c == '\\' || c == '\'':
			b.WriteByte('\\')
			b.WriteByte(c)
		case namedControls[c] != "":
			b.WriteString(namedControls[c])
		case c < ' ' || c == 0x7f:
			_, _ = fmt.Fprintf(&b, `\x%02x`, c)
		default:
			b.WriteByte(c)
		}
	}
	return b.String()
}

// isEchoOption reports whether w is one of echo's option words: - and
// then only the letters n, e and E.
func isEchoOption(w string) bool {
	return len(w) > 1 && w[0] == '-' && strings.Trim(w[1:], "neE") == ""
}
