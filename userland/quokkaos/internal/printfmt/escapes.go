package printfmt

import (
	"strconv"
	"strings"
)

// simpleEscapes are the one-letter backslash escapes of printf and echo -e.
var simpleEscapes = map[byte]string{
	'\\': "\\", 'a': "\a", 'b': "\b", 'e': "\x1b", 'E': "\x1b", 'f': "\f", 'n': "\n",
	'r': "\r", 't': "\t", 'v': "\v",
}

// ExpandEscapes interprets echo -e's escapes in s (those of printf's %b:
// \\ \a \b \c \e \f \n \r \t \v, \0NNN and \xHH) and reports whether a \c
// cut it short, after which nothing more is to be printed.
func ExpandEscapes(s string) (string, bool) {
	return expandEscapes(s, true)
}

// escapeAt interprets the backslash escape at the start of s and returns
// its text, how many bytes it used, and whether it was \c. In bMode — echo
// -e and printf's %b — octal is \0nnn and \c ends the output; in a printf
// format octal is \nnn and \" \' are escapes. Anything else stays as written.
func escapeAt(s string, bMode bool) (string, int, bool) {
	if len(s) < 2 {
		return "\\", 1, false
	}
	c := s[1]
	if text, ok := simpleEscapes[c]; ok {
		return text, 2, false
	}
	switch {
	case c == 'c' && bMode:
		return "", 2, true
	case (c == '"' || c == '\'') && !bMode:
		return string(c), 2, false
	case c == 'x':
		return numericEscape(s, 2, 16, 2)
	case c == '0' && bMode:
		return octalZeroEscape(s)
	case c >= '0' && c <= '7' && !bMode:
		return numericEscape(s, 1, 8, 3)
	}
	return s[:2], 2, false
}

// numericEscape reads up to maxDigits digits of base from s[from:] as one
// byte. With no digit at all the escape stays literal.
func numericEscape(s string, from, base, maxDigits int) (string, int, bool) {
	end := from
	for end < len(s) && end-from < maxDigits && digitIn(s[end], base) {
		end++
	}
	if end == from {
		return s[:from], from, false
	}
	v, _ := strconv.ParseUint(s[from:end], base, 16)
	return string([]byte{byte(v)}), end, false // #nosec G115 -- a byte escape wraps as C's does
}

// octalZeroEscape is echo's \0nnn: up to three octal digits after the 0,
// and a NUL byte when there are none.
func octalZeroEscape(s string) (string, int, bool) {
	text, n, _ := numericEscape(s, 2, 8, 3)
	if n == 2 {
		return "\x00", 2, false
	}
	return text, n, false
}

// expandEscapes interprets every escape in s (bMode as for escapeAt) and
// reports whether a \c cut it short.
func expandEscapes(s string, bMode bool) (string, bool) {
	var b strings.Builder
	for {
		i := strings.IndexByte(s, '\\')
		if i < 0 {
			b.WriteString(s)
			return b.String(), false
		}
		b.WriteString(s[:i])
		text, n, stop := escapeAt(s[i:], bMode)
		b.WriteString(text)
		if stop {
			return b.String(), true
		}
		s = s[i+n:]
	}
}
