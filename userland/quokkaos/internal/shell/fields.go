package shell

import (
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/pattern"
)

// defaultIFS is IFS when it is unset.
const defaultIFS = " \t\n"

// ifs is the current field separators.
func (s *Shell) ifs() string {
	v, ok := s.vars.get("IFS")
	if !ok {
		return defaultIFS
	}
	return v
}

// splitFields splits raw fields on IFS (XCU 2.6.5) and drops the empty
// unquoted ones.
func (s *Shell) splitFields(raw []rawField) []field {
	ifs := s.ifs()
	var out []field
	for _, rf := range raw {
		sp := &splitter{ifs: ifs}
		for _, seg := range rf.segs {
			if seg.splittable && ifs != "" {
				sp.split(seg.text)
			} else {
				sp.text(seg.text, seg.quoted)
			}
		}
		out = append(out, sp.finish()...)
	}
	return out
}

// splitter cuts one raw field into fields. IFS white space separates
// fields and runs of it count once; any other IFS byte delimits exactly one
// field, absorbing white space around it, so "a::b" with IFS=: is three.
type splitter struct {
	ifs         string
	fields      []field
	cur         fieldBuilder
	afterWhite  bool // a field was just ended by IFS white space
	pendingText strings.Builder
}

// fieldBuilder accumulates one field.
type fieldBuilder struct {
	value, pattern strings.Builder
	glob, started  bool
}

// text appends text that is not split.
func (sp *splitter) text(t string, quoted bool) {
	sp.flushPending()
	sp.cur.add(t, quoted)
	sp.afterWhite = sp.afterWhite && t == "" && !quoted
}

// split appends an unquoted expansion, cutting it at IFS bytes.
func (sp *splitter) split(t string) {
	for i := 0; i < len(t); i++ {
		c := t[i]
		switch {
		case !strings.ContainsRune(sp.ifs, rune(c)):
			sp.pendingText.WriteByte(c)
			sp.afterWhite = false
		case isIFSWhite(c):
			sp.whiteDelimiter()
		default:
			sp.hardDelimiter()
		}
	}
	sp.flushPending()
}

// whiteDelimiter ends a started field at IFS white space.
func (sp *splitter) whiteDelimiter() {
	sp.flushPending()
	if sp.cur.started {
		sp.emit()
		sp.afterWhite = true
	}
}

// hardDelimiter ends a field at a non-white IFS byte, even an empty one —
// unless white space has just ended it.
func (sp *splitter) hardDelimiter() {
	sp.flushPending()
	if sp.afterWhite {
		sp.afterWhite = false
		return
	}
	sp.emit()
}

// flushPending moves collected unquoted bytes into the field.
func (sp *splitter) flushPending() {
	if sp.pendingText.Len() > 0 {
		sp.cur.add(sp.pendingText.String(), false)
		sp.pendingText.Reset()
	}
}

// emit ends the current field.
func (sp *splitter) emit() {
	sp.fields = append(sp.fields, sp.cur.field())
	sp.cur = fieldBuilder{}
}

// finish ends the last field if anything started it.
func (sp *splitter) finish() []field {
	sp.flushPending()
	if sp.cur.started {
		sp.emit()
	}
	return sp.fields
}

// add appends text, quoted or not.
func (b *fieldBuilder) add(t string, quoted bool) {
	b.value.WriteString(t)
	if quoted {
		b.pattern.WriteString(pattern.Escape(t))
		b.started = true
		return
	}
	b.pattern.WriteString(t)
	b.glob = b.glob || pattern.HasMeta(t)
	b.started = b.started || t != ""
}

// field is what was built.
func (b *fieldBuilder) field() field {
	return field{value: b.value.String(), pattern: b.pattern.String(), glob: b.glob}
}

// isIFSWhite reports whether c is white space for field splitting.
func isIFSWhite(c byte) bool { return c == ' ' || c == '\t' || c == '\n' }
