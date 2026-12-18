package shell

import (
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/pattern"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// expander builds the fields of one word: it visits the word's parts, and
// keeps which text was quoted (not split, not globbed) and which came from
// an unquoted expansion (split on IFS). "$@" starts new fields.
type expander struct {
	s         *Shell
	fields    []rawField
	quoted    bool // inside "…"
	splitLits bool // literal text splits too: the word of an unquoted ${x-word}
	size      int
}

// expandRaw expands a word's parts into raw fields.
func (s *Shell) expandRaw(w *syntax.Word) ([]rawField, error) {
	e := &expander{s: s, fields: []rawField{{}}}
	err := e.parts(w.Parts)
	return e.fields, err
}

// expandFields expands words into fields — parameters, substitutions and
// arithmetic, then splitting and pathname expansion — as for a command's
// arguments or a for list.
func (s *Shell) expandFields(words []*syntax.Word) ([]string, error) {
	var out []string
	total := 0
	for _, w := range words {
		raw, err := s.expandRaw(s.tilde(w))
		if err != nil {
			return nil, err
		}
		for _, f := range s.splitFields(raw) {
			for _, g := range s.globField(f) {
				out, total = append(out, g), total+len(g)
			}
		}
		if len(out) > s.limits.MaxFields || total > s.limits.MaxValue {
			return nil, s.tooLarge()
		}
	}
	return out, nil
}

// expandString expands a word into one string, unsplit and unglobbed, as for
// an assignment, a case word, a redirection target or a here-document.
func (s *Shell) expandString(w *syntax.Word) (string, error) {
	raw, err := s.expandRaw(w)
	return joinFields(raw, false), err
}

// expandPattern expands a word into a pattern in which the quoted parts
// match only themselves, as for case and ${x#pattern}.
func (s *Shell) expandPattern(w *syntax.Word) (string, error) {
	raw, err := s.expandRaw(s.tilde(w))
	return joinFields(raw, true), err
}

// tooLarge reports an expansion past Limits and ends the script.
func (s *Shell) tooLarge() error {
	s.errorf("%s", errTooLarge)
	return s.fatal(1)
}

// parts visits each part in turn.
func (e *expander) parts(parts []syntax.WordPart) error {
	for _, p := range parts {
		if err := p.Accept(e); err != nil {
			return err
		}
	}
	return nil
}

// add appends text to the current field.
func (e *expander) add(text string, quoted, splittable bool) error {
	e.size += len(text)
	if e.size > e.s.limits.MaxValue {
		return e.s.tooLarge()
	}
	f := &e.fields[len(e.fields)-1]
	f.segs = append(f.segs, segment{text: text, quoted: quoted, splittable: splittable})
	return nil
}

// addValue appends an expansion's result: split when unquoted.
func (e *expander) addValue(v string) error { return e.add(v, e.quoted, !e.quoted) }

// breakField starts a new field ("$@").
func (e *expander) breakField() { e.fields = append(e.fields, rawField{}) }

func (e *expander) VisitLit(p *syntax.Lit) error {
	return e.add(p.Value, e.quoted, e.splitLits && !e.quoted)
}

func (e *expander) VisitQuoted(p *syntax.Quoted) error { return e.add(p.Value, true, false) }

// VisitDoubleQuoted expands "…". It makes the field survive being empty —
// except "$@" with no parameters, which is no field at all.
func (e *expander) VisitDoubleQuoted(p *syntax.DoubleQuoted) error {
	if !isBareAt(p) || len(e.s.params) > 0 {
		if err := e.add("", true, false); err != nil {
			return err
		}
	}
	saved := e.quoted
	e.quoted = true
	err := e.parts(p.Parts)
	e.quoted = saved
	return err
}

// VisitCmdSubst expands $(…).
func (e *expander) VisitCmdSubst(p *syntax.CmdSubst) error {
	out, err := e.s.commandSubst(p.Stmts)
	if err != nil {
		return err
	}
	return e.addValue(out)
}

// VisitArith expands $((…)).
func (e *expander) VisitArith(p *syntax.ArithExp) error {
	v, err := e.s.arithmetic(p.Expr)
	if err != nil {
		return err
	}
	return e.addValue(strconv.FormatInt(v, 10))
}

// expandArg expands the word of ${x-word} into the current fields; unquoted,
// even its literal text is split.
func (e *expander) expandArg(w *syntax.Word) error {
	saved := e.splitLits
	e.splitLits = !e.quoted
	err := e.parts(w.Parts)
	e.splitLits = saved
	return err
}

// isBareAt reports whether "…" holds exactly "$@".
func isBareAt(p *syntax.DoubleQuoted) bool {
	if len(p.Parts) != 1 {
		return false
	}
	pe, ok := p.Parts[0].(*syntax.ParamExp)
	return ok && pe.Name == "@" && pe.Op == syntax.ParamPlain
}

// joinFields joins raw fields with spaces into one string; as a pattern,
// quoted text is escaped so it matches only itself.
func joinFields(raw []rawField, asPattern bool) string {
	var b strings.Builder
	for i, f := range raw {
		if i > 0 {
			b.WriteByte(' ')
		}
		for _, seg := range f.segs {
			if asPattern && seg.quoted {
				b.WriteString(pattern.Escape(seg.text))
			} else {
				b.WriteString(seg.text)
			}
		}
	}
	return b.String()
}
