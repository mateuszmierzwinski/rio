package sed

import "regexp"

// matches is whether c's addresses select the current line, after its !.
func (m *machine) matches(c *command) bool {
	if c.a1 == nil {
		return !c.negate
	}
	var hit bool
	if c.a2 == nil {
		hit = m.matchOne(c.a1)
	} else {
		hit = m.matchRange(c)
	}
	return hit != c.negate
}

// matchOne is whether one address selects the current line.
func (m *machine) matchOne(a *address) bool {
	switch a.kind {
	case addrLine:
		return m.lineNo == a.n
	case addrLast:
		return m.in.isLast()
	case addrRegex:
		re := m.regexFor(a.re)
		return re != nil && re.MatchString(m.ps)
	case addrStep:
		return stepMatches(m.lineNo, a.n, a.step)
	}
	return false
}

// matchRange is a two-address command's test, moving its range along.
func (m *machine) matchRange(c *command) bool {
	if c.state == rangeActive {
		return m.continueRange(c)
	}
	if !m.matchOne(c.a1) {
		return false
	}
	m.startRange(c)
	return true
}

// startRange opens c's range at the line its first address matched,
// unless the second address already ends it there.
func (m *machine) startRange(c *command) {
	switch a2 := c.a2; a2.kind {
	case addrLine:
		m.openRangeIf(c, a2.n > m.lineNo, a2.n)
	case addrPlus:
		m.openRangeIf(c, a2.n > 0, m.lineNo+a2.n)
	case addrTilde:
		m.openRangeIf(c, a2.n > 0 && m.lineNo%a2.n != 0, 0)
	default:
		c.state = rangeActive
	}
}

// openRangeIf makes c's range active, ending at line end, when open.
func (m *machine) openRangeIf(c *command, open bool, end int) {
	if open {
		c.state, c.rangeEnd = rangeActive, end
	}
}

// continueRange is whether an active range still selects the current line,
// closing it at its last.
func (m *machine) continueRange(c *command) bool {
	switch a2 := c.a2; a2.kind {
	case addrLine, addrPlus:
		if m.lineNo >= c.rangeEnd {
			c.state = rangeIdle
		}
		return m.lineNo <= c.rangeEnd
	case addrTilde:
		if m.lineNo%a2.n == 0 {
			c.state = rangeIdle
		}
		return true
	}
	if m.matchOne(c.a2) {
		c.state = rangeIdle
	}
	return true
}

// resetRanges closes every range, except that 0,/RE/ starts open: its
// regex may end it on the very first line.
func (m *machine) resetRanges() {
	for _, c := range m.prog.cmds {
		c.state = rangeIdle
		if c.a1 != nil && c.a1.kind == addrZero {
			c.state = rangeActive
		}
	}
}

// regexFor is re, or for an empty regex the last one used; it records the
// one returned as the last used. nil, with m.err set, when there is none.
func (m *machine) regexFor(re *regexp.Regexp) *regexp.Regexp {
	if re == nil {
		re = m.lastRE
	}
	if re == nil {
		m.err = ErrNoPrevRegex
		return nil
	}
	m.lastRE = re
	return re
}
