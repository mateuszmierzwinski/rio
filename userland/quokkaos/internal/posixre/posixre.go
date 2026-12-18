// Package posixre compiles POSIX regular expressions — basic (BRE, grep and
// sed's default) and extended (ERE, grep -E, sed -E) — into Go's regexp.
//
// Go's engine is RE2: linear time, so no pattern can make grep or sed run
// for ever on a hostile line, and **no back-references**. A pattern that
// uses one (`\(a\)\1`) is refused with ErrBackReference rather than
// silently matching something else. Everything else POSIX defines is
// translated: BRE's `\( \) \{ \} \+ \? \|` (the last three GNU extensions),
// bracket expressions with classes (`[[:alpha:]]`), a literal `*` where
// POSIX says it is one, `\< \>` as word boundaries, and `^`/`$` anchoring
// only where they are anchors.
package posixre

import (
	"errors"
	"regexp"
	"strings"
)

// Errors a pattern can be refused with.
var (
	// ErrBackReference is \1 to \9 in a pattern, which RE2 cannot match.
	ErrBackReference = errors.New("back-references are not supported")
	// ErrUnterminated is a bracket expression with no closing ].
	ErrUnterminated = errors.New("unterminated [")
	// ErrTrailingBackslash is a pattern ending in a lone \.
	ErrTrailingBackslash = errors.New("trailing backslash")
	// ErrUnmatchedBrace is a BRE interval \{ with no closing \}.
	ErrUnmatchedBrace = errors.New("unmatched \\{")
)

// Options say how to read a pattern.
type Options struct {
	Extended   bool // ERE rather than BRE
	IgnoreCase bool
	Literal    bool // grep -F: the pattern is a fixed string
}

// Compile is pattern as a Go regexp.
func Compile(pattern string, o Options) (*regexp.Regexp, error) {
	expr, err := Translate(pattern, o)
	if err != nil {
		return nil, err
	}
	if o.IgnoreCase {
		expr = "(?i)" + expr
	}
	return regexp.Compile(expr)
}

// Translate is pattern in Go's syntax.
func Translate(pattern string, o Options) (string, error) {
	if o.Literal {
		return regexp.QuoteMeta(pattern), nil
	}
	t := &translator{src: pattern, ere: o.Extended}
	return t.run()
}

// translator walks one pattern, writing Go syntax.
type translator struct {
	src string
	ere bool
	i   int
	out strings.Builder
}

// run translates the whole pattern.
func (t *translator) run() (string, error) {
	for t.i < len(t.src) {
		if err := t.step(); err != nil {
			return "", err
		}
	}
	return t.out.String(), nil
}

// step translates one element at t.i.
func (t *translator) step() error {
	c := t.src[t.i]
	switch {
	case c == '\\':
		return t.escape()
	case c == '[':
		return t.bracket()
	case c == '*' && t.atStart():
		t.out.WriteString(`\*`) // a leading * is literal in BRE, and harmless to treat so in ERE
	case c == '^' && !t.ere && t.i != 0 && !t.afterGroupOpen():
		t.out.WriteString(`\^`)
	case c == '$' && !t.ere && t.i != len(t.src)-1 && !t.beforeGroupClose():
		t.out.WriteString(`\$`)
	case !t.ere && strings.IndexByte("(){}|+?", c) >= 0:
		t.out.WriteString(`\` + string(c)) // special only when escaped, in BRE
	default:
		t.out.WriteByte(c)
	}
	t.i++
	return nil
}

// atStart is whether t.i begins an expression: the start, or just after
// an opening group or an alternation.
func (t *translator) atStart() bool {
	return t.i == 0 || t.afterGroupOpen() || t.afterAlternation()
}

// afterGroupOpen is whether t.i follows a group's opening.
func (t *translator) afterGroupOpen() bool {
	if t.ere {
		return t.i >= 1 && t.src[t.i-1] == '('
	}
	return t.i >= 2 && t.src[t.i-2:t.i] == `\(`
}

// afterAlternation is whether t.i follows |.
func (t *translator) afterAlternation() bool {
	if t.ere {
		return t.i >= 1 && t.src[t.i-1] == '|'
	}
	return t.i >= 2 && t.src[t.i-2:t.i] == `\|`
}

// beforeGroupClose is whether t.i is followed by a group's close.
func (t *translator) beforeGroupClose() bool {
	return strings.HasPrefix(t.src[t.i+1:], `\)`)
}

// escape translates a backslash sequence.
func (t *translator) escape() error {
	if t.i+1 >= len(t.src) {
		return ErrTrailingBackslash
	}
	c := t.src[t.i+1]
	t.i += 2
	switch {
	case c >= '1' && c <= '9':
		return ErrBackReference
	case !t.ere && c == '{' && !strings.Contains(t.src[t.i:], `\}`):
		return ErrUnmatchedBrace
	case !t.ere && strings.IndexByte("(){}|+?", c) >= 0:
		t.out.WriteByte(c) // the BRE operator
	case c == '<' || c == '>':
		t.out.WriteString(`\b`)
	case strings.IndexByte("wWsSbB", c) >= 0:
		t.out.WriteString(`\` + string(c))
	default:
		t.out.WriteString(regexp.QuoteMeta(string(c)))
	}
	return nil
}

// bracket copies a bracket expression, whose contents POSIX and Go read
// alike once a backslash inside it is taken literally, as POSIX does.
func (t *translator) bracket() error {
	end := bracketEnd(t.src, t.i)
	if end < 0 {
		return ErrUnterminated
	}
	t.out.WriteString(strings.ReplaceAll(t.src[t.i:end+1], `\`, `\\`))
	t.i = end + 1
	return nil
}

// bracketEnd is the index of the ] closing the bracket expression opening at
// start: a ] first (or after ^) is a member, and [:class:], [=x=] and [.x.]
// are skipped whole. -1 when there is none.
func bracketEnd(s string, start int) int {
	i := start + 1
	if i < len(s) && s[i] == '^' {
		i++
	}
	if i < len(s) && s[i] == ']' {
		i++
	}
	for ; i < len(s); i++ {
		if s[i] == '[' && i+1 < len(s) && strings.IndexByte(":=.", s[i+1]) >= 0 {
			if j := strings.Index(s[i+2:], string(s[i+1])+"]"); j >= 0 {
				i += j + 3
				continue
			}
		}
		if s[i] == ']' {
			return i
		}
	}
	return -1
}
