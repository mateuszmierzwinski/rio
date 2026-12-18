// Package pattern is the shell's pattern matching notation (POSIX XCU 2.13):
// `*`, `?`, bracket expressions with ranges, negation and character classes,
// and backslash escapes. It is used by `case`, by the `${x#p}` family and by
// pathname expansion. Matching is per byte, as in the C locale.
//
// The matcher backtracks only to the most recent `*`, so its cost is bounded
// by len(pattern)*len(name) whatever the input: a hostile pattern cannot make
// it exponential.
package pattern

// Match reports whether the whole of name matches pattern.
func Match(pattern, name string) bool {
	m := matcher{pat: pattern, name: name, starP: -1}
	for m.n < len(name) || m.p < len(pattern) {
		if m.p < len(pattern) && m.step() {
			continue
		}
		if !m.backtrack() {
			return false
		}
	}
	return true
}

// matcher is the state of one Match: positions in the pattern and the name,
// and where the last `*` was seen so a failed path can resume after it.
type matcher struct {
	pat, name    string
	p, n         int
	starP, starN int
}

// step consumes one pattern element against the name; false when it cannot.
func (m *matcher) step() bool {
	switch m.pat[m.p] {
	case '*':
		m.starP, m.starN = m.p, m.n
		m.p++
		return true
	case '?':
		return m.advanceIf(m.n < len(m.name), 1)
	case '[':
		return m.bracket()
	case '\\':
		if m.p+1 < len(m.pat) {
			return m.advanceIf(m.n < len(m.name) && m.name[m.n] == m.pat[m.p+1], 2)
		}
	}
	return m.advanceIf(m.n < len(m.name) && m.name[m.n] == m.pat[m.p], 1)
}

// advanceIf moves past width pattern bytes and one name byte when ok.
func (m *matcher) advanceIf(ok bool, width int) bool {
	if ok {
		m.p += width
		m.n++
	}
	return ok
}

// bracket matches a bracket expression; an unterminated one is a literal `[`.
func (m *matcher) bracket() bool {
	if m.n >= len(m.name) {
		return false
	}
	matched, width, ok := matchBracket(m.pat[m.p:], m.name[m.n])
	if !ok {
		return m.advanceIf(m.name[m.n] == '[', 1)
	}
	return m.advanceIf(matched, width)
}

// backtrack resumes after the last `*`, letting it swallow one more byte.
func (m *matcher) backtrack() bool {
	if m.starP < 0 || m.starN >= len(m.name) {
		return false
	}
	m.starN++
	m.p, m.n = m.starP+1, m.starN
	return true
}

// matchBracket matches c against the bracket expression at the start of pat.
// It returns whether c matched, the expression's width, and ok=false when
// the expression has no closing `]` (and so is not one).
func matchBracket(pat string, c byte) (bool, int, bool) {
	i, negate := 1, false
	if i < len(pat) && (pat[i] == '!' || pat[i] == '^') {
		negate, i = true, i+1
	}
	matched, first := false, true
	for i < len(pat) {
		if pat[i] == ']' && !first {
			return matched != negate, i + 1, true
		}
		hit, width := bracketItem(pat[i:], c)
		matched, first, i = matched || hit, false, i+width
	}
	return false, 0, false
}

// bracketItem matches one item of a bracket expression — a class, a range or
// a single (possibly escaped) byte — and returns its width.
func bracketItem(pat string, c byte) (bool, int) {
	if len(pat) > 1 && pat[0] == '[' && pat[1] == ':' {
		if hit, width, ok := matchClass(pat, c); ok {
			return hit, width
		}
	}
	lo, width := itemByte(pat)
	if width < len(pat)-1 && pat[width] == '-' && pat[width+1] != ']' {
		hi, w2 := itemByte(pat[width+1:])
		return lo <= c && c <= hi, width + 1 + w2
	}
	return c == lo, width
}

// itemByte is the byte an item stands for and its width (2 when escaped).
func itemByte(pat string) (byte, int) {
	if pat[0] == '\\' && len(pat) > 1 {
		return pat[1], 2
	}
	return pat[0], 1
}

// matchClass matches a `[:name:]` class; ok is false when it is not one.
func matchClass(pat string, c byte) (bool, int, bool) {
	for end := 2; end+1 < len(pat); end++ {
		if pat[end] == ':' && pat[end+1] == ']' {
			test, known := classes[pat[2:end]]
			if !known {
				return false, 0, false
			}
			return test.has(c), end + 2, true
		}
	}
	return false, 0, false
}
