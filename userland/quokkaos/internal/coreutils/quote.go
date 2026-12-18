package coreutils

import (
	"fmt"
	"strings"
	"syscall"
	"unicode"
	"unicode/utf8"
)

// safeInName are the characters a name may hold and still be printed bare
// by Quote: what GNU's shell-escape style leaves unquoted.
const safeInName = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./+-:,@%^="

// Quote is a name as GNU's messages print an operand (`cat: x: No such
// file…`): bare when it holds only safe characters, otherwise as
// QuoteAlways does. A name with a control character can therefore never
// drive the terminal it is printed on or forge another line of output.
func Quote(name string) string {
	if name != "" && strings.Trim(name, safeInName) == "" {
		return name
	}
	return QuoteAlways(name)
}

// Printable is text GNU prints as it is (a name in a head or tail header,
// after wc's counts, a line sort -c reports): s itself, unless it holds a
// control character or invalid UTF-8, when it is QuoteAlways(s), so it
// cannot drive the terminal or forge another line of output.
func Printable(s string) string {
	if utf8.ValidString(s) && !strings.ContainsFunc(s, unicode.IsControl) {
		return s
	}
	return QuoteAlways(s)
}

// QuoteAlways is a name in GNU's shell-escape-always style (`cp: cannot
// stat 'x'`): in single quotes, a quote inside written '\”, and control
// characters or invalid UTF-8 written $'\n' or $'\ooo' outside them.
func QuoteAlways(name string) string {
	var b strings.Builder
	open := false
	for i := 0; i < len(name); {
		r, size := utf8.DecodeRuneInString(name[i:])
		open = writeQuotedPart(&b, open, escapeOf(name[i:i+size], r), name[i:i+size])
		i += size
	}
	if b.Len() == 0 {
		return "''"
	}
	if open {
		b.WriteByte('\'')
	}
	return b.String()
}

// writeQuotedPart adds one character to a quoted name, opening or closing
// the single quotes around it; it returns whether they are left open.
func writeQuotedPart(b *strings.Builder, open bool, esc, raw string) bool {
	if esc != "" {
		if open {
			b.WriteByte('\'')
		}
		b.WriteString("$'" + esc + "'")
		return false
	}
	if !open {
		b.WriteByte('\'')
	}
	if raw == "'" {
		b.WriteString(`'\''`)
	} else {
		b.WriteString(raw)
	}
	return true
}

// quoteEscapes are the control characters GNU's quoting writes with a C
// escape of their own; any other one is written as octal bytes.
var quoteEscapes = map[rune]string{
	'\a': `\a`, '\b': `\b`, '\f': `\f`, '\n': `\n`, '\r': `\r`, '\t': `\t`, '\v': `\v`,
}

// escapeOf is the $'…' escape of one character raw (decoded as r), "" when
// it prints as is: a C escape, or octal bytes for any other control
// character (C0, DEL or C1) and for a byte that is not UTF-8.
func escapeOf(raw string, r rune) string {
	if e, ok := quoteEscapes[r]; ok {
		return e
	}
	if (r == utf8.RuneError && len(raw) == 1) || unicode.IsControl(r) {
		return octalBytes(raw)
	}
	return ""
}

// octalBytes is each byte of s as \ooo.
func octalBytes(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		fmt.Fprintf(&b, `\%03o`, s[i])
	}
	return b.String()
}

// ErrText is an error as GNU's messages word it: an errno with a capital
// first letter ("No such file or directory", as strerror says it), with
// any *fs.PathError or *os.LinkError wrapping removed; other errors as
// they are. An errno wrapped in a message of its own ("x: %w") is not
// unwrapped, so the message is kept; such a message words its reason
// with ErrText itself.
func ErrText(err error) string {
	err = cleanErr(err)
	errno, ok := err.(syscall.Errno)
	if !ok {
		return err.Error()
	}
	s := errno.Error()
	if s == "" {
		return s
	}
	return strings.ToUpper(s[:1]) + s[1:]
}
