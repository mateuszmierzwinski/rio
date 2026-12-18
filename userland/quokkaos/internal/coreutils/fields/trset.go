package fields

import (
	"bytes"
	"strconv"
	"strings"
)

// maxRepeat bounds a [c*n] count, so a hostile SET cannot ask for
// gigabytes; nothing past 256 characters can change what tr does anyway
// beyond the length of SET1.
const maxRepeat = 1 << 20

// classRanges are the characters of each [:class:] (the C locale), as
// ascending byte ranges.
var classRanges = map[string][][2]byte{
	"alpha":  {{'A', 'Z'}, {'a', 'z'}},
	"digit":  {{'0', '9'}},
	"alnum":  {{'0', '9'}, {'A', 'Z'}, {'a', 'z'}},
	"upper":  {{'A', 'Z'}},
	"lower":  {{'a', 'z'}},
	"space":  {{'\t', '\r'}, {' ', ' '}},
	"blank":  {{'\t', '\t'}, {' ', ' '}},
	"punct":  {{'!', '/'}, {':', '@'}, {'[', '`'}, {'{', '~'}},
	"print":  {{' ', '~'}},
	"graph":  {{'!', '~'}},
	"cntrl":  {{0, 31}, {127, 127}},
	"xdigit": {{'0', '9'}, {'A', 'F'}, {'a', 'f'}},
}

// charEscapes are tr's backslash escapes other than \NNN.
var charEscapes = map[byte]byte{'a': '\a', 'b': '\b', 'f': '\f', 'n': '\n', 'r': '\r', 't': '\t', 'v': '\v'}

// parseSet reads a tr SET: characters, escapes, ranges, [:class:],
// [=c=], [c*n] and [c*].
func parseSet(s string) ([]setToken, error) {
	p := &setParser{s: s}
	for p.i < len(p.s) {
		if err := p.parseOne(); err != nil {
			return nil, err
		}
	}
	return p.tokens, nil
}

// parseOne reads the next construct; a '[' that starts none is a literal.
func (p *setParser) parseOne() error {
	if p.s[p.i] == '[' {
		if ok, err := p.parseBracket(); ok || err != nil {
			return err
		}
	}
	return p.parseCharOrRange()
}

// parseBracket reads [:class:], [=c=] or [c*n] at p.i; ok is false when
// none is there.
func (p *setParser) parseBracket() (bool, error) {
	rest := p.s[p.i:]
	switch {
	case strings.HasPrefix(rest, "[:"):
		return p.parseClass(rest)
	case strings.HasPrefix(rest, "[="):
		return p.parseEquiv(rest), nil
	}
	return p.parseRepeat(rest)
}

// parseClass reads [:name:].
func (p *setParser) parseClass(rest string) (bool, error) {
	end := strings.Index(rest[2:], ":]")
	if end < 0 {
		return false, nil
	}
	name := rest[2 : 2+end]
	chars, ok := classChars(name)
	if !ok {
		return false, trSetError{"class", name}
	}
	p.tokens = append(p.tokens, setToken{chars: chars, class: name})
	p.i += 2 + end + 2
	return true, nil
}

// parseEquiv reads [=c=], which in the C locale is c alone.
func (p *setParser) parseEquiv(rest string) bool {
	c, n := readSetChar(rest, 2)
	if !strings.HasPrefix(rest[n:], "=]") {
		return false
	}
	p.tokens = append(p.tokens, setToken{chars: []byte{c}})
	p.i += n + 2
	return true
}

// parseRepeat reads [c*n] (n octal with a leading 0) or [c*], a fill.
func (p *setParser) parseRepeat(rest string) (bool, error) {
	if len(rest) < 2 {
		return false, nil
	}
	c, n := readSetChar(rest, 1)
	if !strings.HasPrefix(rest[n:], "*") {
		return false, nil
	}
	end := strings.IndexByte(rest[n+1:], ']')
	if end < 0 {
		return false, nil
	}
	count, err := parseRepeatCount(rest[n+1 : n+1+end])
	if err != nil {
		return false, err
	}
	if count == 0 {
		p.tokens = append(p.tokens, setToken{chars: []byte{c}, fill: true})
	} else {
		p.tokens = append(p.tokens, setToken{chars: bytes.Repeat([]byte{c}, count)})
	}
	p.i += n + 1 + end + 1
	return true, nil
}

// parseCharOrRange reads one character, or a range c1-c2.
func (p *setParser) parseCharOrRange() error {
	c, n := readSetChar(p.s, p.i)
	if n+1 < len(p.s) && p.s[n] == '-' {
		c2, m := readSetChar(p.s, n+1)
		if c2 < c {
			return trSetError{"range", p.s[p.i:m]}
		}
		p.tokens = append(p.tokens, setToken{chars: byteRange(c, c2)})
		p.i = m
		return nil
	}
	p.tokens = append(p.tokens, setToken{chars: []byte{c}})
	p.i = n
	return nil
}

// readSetChar is the character at s[i], escapes decoded, and the index
// after it.
func readSetChar(s string, i int) (byte, int) {
	if i >= len(s) {
		return 0, i
	}
	if s[i] != '\\' || i+1 == len(s) {
		return s[i], i + 1
	}
	if n := octalRun(s[i+1:]); n > 0 {
		v, _ := strconv.ParseUint(s[i+1:i+1+n], 8, 8)
		return byte(v), i + 1 + n
	}
	if c, ok := charEscapes[s[i+1]]; ok {
		return c, i + 2
	}
	return s[i+1], i + 2
}

// octalRun is how many octal digits (at most three, worth at most 0377)
// s starts with.
func octalRun(s string) int {
	n := 0
	for n < len(s) && n < 3 && s[n] >= '0' && s[n] <= '7' {
		n++
	}
	if n == 3 && s[0] > '3' {
		n = 2
	}
	return n
}

// parseRepeatCount is the n of [c*n]: 0 for none (a fill), octal with a
// leading 0, else decimal.
func parseRepeatCount(s string) (int, error) {
	if s == "" {
		return 0, nil
	}
	base := 10
	if s[0] == '0' {
		base = 8
	}
	v, err := strconv.ParseUint(s, base, 32)
	if err != nil || v > maxRepeat {
		return 0, trSetError{"repeat", s}
	}
	return int(v), nil
}

// byteRange is every byte from lo to hi, inclusive.
func byteRange(lo, hi byte) []byte {
	out := make([]byte, 0, int(hi)-int(lo)+1)
	for c := int(lo); c <= int(hi); c++ {
		out = append(out, byte(c)) // #nosec G115 -- c runs from lo to hi, both bytes
	}
	return out
}

// classChars is the characters of [:name:]; ok is false for no such class.
func classChars(name string) ([]byte, bool) {
	ranges, ok := classRanges[name]
	var out []byte
	for _, r := range ranges {
		out = append(out, byteRange(r[0], r[1])...)
	}
	return out, ok
}

// expandSet is a SET's characters, a fill repeated to make target in all.
func expandSet(tokens []setToken, target int) []byte {
	fixed := 0
	for _, t := range tokens {
		if !t.fill {
			fixed += len(t.chars)
		}
	}
	var out []byte
	for _, t := range tokens {
		if t.fill {
			out = append(out, bytes.Repeat(t.chars[:1], max(0, target-fixed))...)
			continue
		}
		out = append(out, t.chars...)
	}
	return out
}

// complementBytes is every byte not in set, ascending.
func complementBytes(set []byte) []byte {
	var in [256]bool
	for _, c := range set {
		in[c] = true
	}
	var out []byte
	for c := 0; c < 256; c++ {
		if !in[c] {
			out = append(out, byte(c))
		}
	}
	return out
}

// fillCount is how many [c*] fills tokens hold.
func fillCount(tokens []setToken) int {
	n := 0
	for _, t := range tokens {
		if t.fill {
			n++
		}
	}
	return n
}

// onlyCaseClasses is whether tokens use no class but upper and lower, the
// only ones SET2 of a translation may.
func onlyCaseClasses(tokens []setToken) bool {
	for _, t := range tokens {
		if t.class != "" && t.class != "upper" && t.class != "lower" {
			return false
		}
	}
	return true
}
