package sed

import (
	"strconv"
	"strings"
)

// executors run each command, by letter.
var executors = map[byte]cmdExecutor{
	'{': noopExec{}, '}': noopExec{}, ':': noopExec{},
	'=': lineNumberExec{}, 'a': appendTextExec{}, 'i': insertExec{}, 'c': changeExec{},
	'b': branchExec{}, 't': branchIfExec{}, 'T': branchUnlessExec{},
	'd': deleteExec{}, 'D': deleteFirstExec{}, 'n': nextExec{}, 'N': appendNextExec{},
	'p': printExec{}, 'P': printFirstExec{}, 'l': listExec{}, 'F': fileNameExec{},
	'g': getExec{}, 'G': getAppendExec{}, 'h': holdExec{}, 'H': holdAppendExec{},
	'x': exchangeExec{}, 'z': zapExec{}, 'q': quitExec{}, 'Q': quitSilentExec{},
	'r': readFileExec{}, 'R': readLineExec{}, 'w': writeExec{}, 'W': writeFirstExec{},
	's': substExec{}, 'y': translitExec{},
}

// noopExec is {, } and :label, which do nothing when reached.
type noopExec struct{}

func (noopExec) exec(*machine, *command) action { return actNext }

// lineNumberExec is =: the line number and a newline.
type lineNumberExec struct{}

func (lineNumberExec) exec(m *machine, _ *command) action {
	m.out.write(strconv.Itoa(m.lineNo) + "\n")
	return actNext
}

// appendTextExec is a: its text, queued for the end of the cycle.
type appendTextExec struct{}

func (appendTextExec) exec(m *machine, c *command) action {
	m.appends = append(m.appends, appendItem{text: c.text})
	return actNext
}

// insertExec is i: its text, now.
type insertExec struct{}

func (insertExec) exec(m *machine, c *command) action {
	m.out.write(c.text)
	return actNext
}

// changeExec is c: delete the pattern space and print the text, which a
// range prints once, at its end.
type changeExec struct{}

func (changeExec) exec(m *machine, c *command) action {
	if c.a2 == nil || c.state != rangeActive {
		m.out.write(c.text)
	}
	return actDelete
}

// branchExec is b: jump to the label, or the end.
type branchExec struct{}

func (branchExec) exec(m *machine, c *command) action {
	m.pc = c.jump
	return actNext
}

// branchIfExec is t: jump when a substitution succeeded since the last
// line was read or the last t.
type branchIfExec struct{}

func (branchIfExec) exec(m *machine, c *command) action {
	if m.tflag {
		m.tflag = false
		m.pc = c.jump
	}
	return actNext
}

// branchUnlessExec is T: jump when none did.
type branchUnlessExec struct{}

func (branchUnlessExec) exec(m *machine, c *command) action {
	if !m.tflag {
		m.pc = c.jump
	}
	m.tflag = false
	return actNext
}

// deleteExec is d.
type deleteExec struct{}

func (deleteExec) exec(*machine, *command) action { return actDelete }

// deleteFirstExec is D: delete through the first newline and restart the
// cycle on the rest without reading; d when there is no newline.
type deleteFirstExec struct{}

func (deleteFirstExec) exec(m *machine, _ *command) action {
	i := strings.IndexByte(m.ps, m.sep)
	if i < 0 {
		return actDelete
	}
	m.ps = m.ps[i+1:]
	return actRestart
}

// nextExec is n: print the pattern space and replace it with the next
// line; at the end of input GNU quits, autoprinting.
type nextExec struct{}

func (nextExec) exec(m *machine, _ *command) action {
	if m.in.isLast() {
		return actQuit
	}
	if !m.quiet {
		m.out.writeLine(m.ps, m.nl)
	}
	m.flushAppends()
	m.readLine()
	return actNext
}

// appendNextExec is N: append a newline and the next line; at the end of
// input GNU prints the pattern space and quits.
type appendNextExec struct{}

func (appendNextExec) exec(m *machine, _ *command) action {
	if m.in.isLast() {
		return actQuit
	}
	m.flushAppends()
	prev := m.ps
	m.readLine()
	m.ps = prev + string(m.sep) + m.ps
	return actNext
}

// printExec is p.
type printExec struct{}

func (printExec) exec(m *machine, _ *command) action {
	m.out.writeLine(m.ps, m.nl)
	return actNext
}

// printFirstExec is P: the pattern space through its first newline.
type printFirstExec struct{}

func (printFirstExec) exec(m *machine, _ *command) action {
	m.writeFirstLine(m.out)
	return actNext
}

// writeFirstLine writes the pattern space's first line to o, for P and W.
func (m *machine) writeFirstLine(o *output) {
	if i := strings.IndexByte(m.ps, m.sep); i >= 0 {
		o.write(m.ps[:i+1])
		return
	}
	o.writeLine(m.ps, m.nl)
}

// listExec is l [N]: the pattern space unambiguously, wrapped.
type listExec struct{}

func (listExec) exec(m *machine, c *command) action {
	width := m.opts.lineLen
	if c.hasNum {
		width = c.num
	}
	m.out.write(formatList(m.ps, width))
	return actNext
}

// fileNameExec is F: the current input file's name ("-" for stdin).
type fileNameExec struct{}

func (fileNameExec) exec(m *machine, _ *command) action {
	m.out.write(m.file + "\n")
	return actNext
}

// getExec is g: the hold space into the pattern space.
type getExec struct{}

func (getExec) exec(m *machine, _ *command) action { m.ps = m.hs; return actNext }

// getAppendExec is G: a newline and the hold space onto the pattern space.
type getAppendExec struct{}

func (getAppendExec) exec(m *machine, _ *command) action {
	m.ps += string(m.sep) + m.hs
	return actNext
}

// holdExec is h: the pattern space into the hold space.
type holdExec struct{}

func (holdExec) exec(m *machine, _ *command) action { m.hs = m.ps; return actNext }

// holdAppendExec is H: a newline and the pattern space onto the hold space.
type holdAppendExec struct{}

func (holdAppendExec) exec(m *machine, _ *command) action {
	m.hs += string(m.sep) + m.ps
	return actNext
}

// exchangeExec is x.
type exchangeExec struct{}

func (exchangeExec) exec(m *machine, _ *command) action {
	m.ps, m.hs = m.hs, m.ps
	return actNext
}

// zapExec is z: empty the pattern space.
type zapExec struct{}

func (zapExec) exec(m *machine, _ *command) action { m.ps = ""; return actNext }

// quitExec is q [EXIT]: autoprint and stop.
type quitExec struct{}

func (quitExec) exec(m *machine, c *command) action {
	m.exit = c.num
	return actQuit
}

// quitSilentExec is Q [EXIT]: stop without printing.
type quitSilentExec struct{}

func (quitSilentExec) exec(m *machine, c *command) action {
	m.exit = c.num
	return actQuitNow
}

// readFileExec is r FILE: the file, queued for the end of the cycle.
type readFileExec struct{}

func (readFileExec) exec(m *machine, c *command) action {
	m.appends = append(m.appends, appendItem{file: c.text, isFile: true})
	return actNext
}

// readLineExec is R FILE: the file's next line, queued.
type readLineExec struct{}

func (readLineExec) exec(m *machine, c *command) action {
	r := m.readerFor(c.text)
	if r == nil {
		return actNext
	}
	if line, _ := r.ReadString(m.sep); line != "" {
		m.appends = append(m.appends, appendItem{text: line})
	}
	return actNext
}

// writeExec is w FILE.
type writeExec struct{}

func (writeExec) exec(m *machine, c *command) action {
	m.wfiles[c.text].writeLine(m.ps, m.nl)
	return actNext
}

// writeFirstExec is W FILE: the first line.
type writeFirstExec struct{}

func (writeFirstExec) exec(m *machine, c *command) action {
	m.writeFirstLine(m.wfiles[c.text])
	return actNext
}

// translitExec is y.
type translitExec struct{}

func (translitExec) exec(m *machine, c *command) action {
	m.ps = translit(m.ps, c.ytab)
	return actNext
}

// substExec is s: replace, then p and w when it did.
type substExec struct{}

func (substExec) exec(m *machine, c *command) action {
	s := c.sub
	re := m.regexFor(s.re)
	if re == nil {
		return actFail
	}
	if !m.substitute(re.FindAllStringSubmatchIndex(m.ps, matchLimit(s)), s) {
		return actNext
	}
	m.tflag = true
	if s.print {
		m.out.writeLine(m.ps, m.nl)
	}
	if s.wfile != "" {
		m.wfiles[s.wfile].writeLine(m.ps, m.nl)
	}
	return actNext
}

// matchLimit is how many matches s needs: all with g, else up to the Nth.
func matchLimit(s *substitution) int {
	if s.global {
		return -1
	}
	return s.nth
}

// substitute replaces the chosen matches in the pattern space; false when
// none was chosen.
func (m *machine) substitute(matches [][]int, s *substitution) bool {
	if len(matches) < s.nth {
		return false
	}
	var b strings.Builder
	last := 0
	for _, loc := range matches[s.nth-1:] {
		b.WriteString(m.ps[last:loc[0]])
		b.WriteString(expandReplacement(s.repl, m.ps, loc))
		last = loc[1]
		if !s.global {
			break
		}
	}
	b.WriteString(m.ps[last:])
	m.ps = b.String()
	return true
}
