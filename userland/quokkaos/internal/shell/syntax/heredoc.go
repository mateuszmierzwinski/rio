package syntax

import (
	"fmt"
	"strings"
)

// addHereDoc queues a here-document; its body is read after the end of the
// line its operator is on.
func (p *Parser) addHereDoc(r *Redirect) {
	delim, quoted := hereDocDelim(r.Target)
	p.pending = append(p.pending, &hereDocReq{
		redir: r, delim: delim, quoted: quoted, strip: r.Op == RedirHereDocTab, line: r.Line,
	})
}

// readHereDocs reads the bodies of every queued here-document, in order.
func (p *Parser) readHereDocs() error {
	pending := p.pending
	p.pending = nil
	for _, h := range pending {
		if err := p.readHereDoc(h); err != nil {
			return err
		}
	}
	return nil
}

// readHereDoc reads lines up to the delimiter (leading tabs stripped for
// <<-) and makes them the body.
func (p *Parser) readHereDoc(h *hereDocReq) error {
	startLine := p.line
	var body strings.Builder
	for {
		if p.eof() {
			if err := p.hereDocAtEOF(h); err != nil {
				return err
			}
			break
		}
		line := p.readLine()
		if h.strip {
			line = strings.TrimLeft(line, "\t")
		}
		if line == h.delim {
			break
		}
		body.WriteString(line)
		body.WriteByte('\n')
	}
	return p.setHereDocBody(h, body.String(), startLine)
}

// readLine consumes one line and returns it without its newline.
func (p *Parser) readLine() string {
	start := p.pos
	for !p.eof() && p.src[p.pos] != '\n' {
		p.advance()
	}
	line := p.src[start:p.pos]
	p.advance()
	return line
}

// hereDocAtEOF handles input that ended before the delimiter: incomplete
// when interactive, otherwise the body ends there with bash's warning.
func (p *Parser) hereDocAtEOF(h *hereDocReq) error {
	if p.cfg.Interactive {
		return &Error{Line: p.line, Msg: msgEOF, Incomplete: true}
	}
	line := p.line
	if p.pos > 0 && p.src[p.pos-1] == '\n' {
		line-- // bash counts the last line that has text
	}
	p.shared.warnings = append(p.shared.warnings, fmt.Sprintf("line %d: "+msgHereDocEOF, line, h.line, h.delim))
	return nil
}

// setHereDocBody stores the body: literal when the delimiter was quoted,
// otherwise parsed for its expansions.
func (p *Parser) setHereDocBody(h *hereDocReq, body string, line int) error {
	if h.quoted {
		h.redir.HereDoc = &Word{Parts: []WordPart{&Quoted{Value: body}}}
		return nil
	}
	parts, err := p.sub(body, line).wordParts(modeHereDoc)
	if err != nil {
		return err
	}
	h.redir.HereDoc = &Word{Parts: parts}
	return nil
}

// hereDocDelim is a delimiter word's text after quote removal, and whether
// any of it was quoted (which makes the body literal).
func hereDocDelim(w *Word) (string, bool) {
	var b strings.Builder
	quoted := false
	for _, part := range w.Parts {
		quoted = delimPart(&b, part) || quoted
	}
	return b.String(), quoted
}

// delimPart appends one part of a delimiter and reports whether it was quoted.
func delimPart(b *strings.Builder, part WordPart) bool {
	switch part := part.(type) {
	case *Lit:
		b.WriteString(part.Value)
	case *Quoted:
		b.WriteString(part.Value)
		return true
	case *DoubleQuoted:
		for _, inner := range part.Parts {
			delimPart(b, inner)
		}
		return true
	case *ParamExp:
		b.WriteString("$" + part.Name)
	}
	return false
}
