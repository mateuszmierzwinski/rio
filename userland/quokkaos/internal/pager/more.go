package pager

import (
	"fmt"
	"io"
	"strings"
)

// moreHandlers is more's prompt keys. Read-only after init.
var moreHandlers = map[rune]moreHandler{
	' ': morePage{}, 'f': morePage{}, 'z': morePage{}, keyPageDown: morePage{},
	'\r': moreLine{}, '\n': moreLine{}, 'j': moreLine{}, keyDown: moreLine{},
	'd': moreHalf{}, 0x04: moreHalf{},
	'q': moreStop{}, 'Q': moreStop{}, ctrlC: moreStop{},
	'/': moreSearch{}, '=': moreWhere{}, 'h': moreHelpKey{}, '?': moreHelpKey{},
}

// morePager is more: lines printed into the terminal's scrollback a
// screenful at a time, with a prompt between; only forward. The text left
// on the screen stays there after it exits.
type morePager struct {
	term    Terminal
	docs    []Document
	keys    <-chan rune
	used    int    // rows printed since the last prompt
	line    int    // the next line of the document being printed
	message string // shown in the next prompt
}

// NewMore pages docs (at least one) as the classic more does.
func NewMore(term Terminal, docs []Document) Session {
	return &morePager{term: term, docs: docs}
}

// Run prints every document, with a header between files when there are
// several, until the text ends or the user quits.
func (m *morePager) Run() error {
	m.keys = readKeys(m.term)
	for _, d := range m.docs {
		if len(m.docs) > 1 {
			m.printRow(fmt.Sprintf("::::::::::::::%s%s%s::::::::::::::", newline, d.Name(), newline))
			m.used += 2
		}
		if !m.page(d) {
			return nil
		}
	}
	return nil
}

// page prints d from its first line, asking at each full screen; false
// when the user quit.
func (m *morePager) page(d Document) bool {
	_, cols := m.term.Size()
	for m.line = 0; m.waitForLine(d); m.line++ {
		if m.used >= m.textRows() && !m.prompt(d) {
			return false
		}
		rows := layoutLine(d.Line(m.line), max(cols, 1), false, nil)
		for _, row := range rows {
			m.printRow(row)
		}
		m.used += len(rows)
	}
	return true
}

// waitForLine waits until line m.line of d has been read, false when d
// ended before it.
func (m *morePager) waitForLine(d Document) bool {
	for d.Lines() <= m.line {
		if d.Done() && d.Lines() <= m.line {
			return false
		}
		<-d.Changed()
	}
	return true
}

// prompt shows --More-- and acts on keys until one resumes printing;
// false when it was q (or the keys ended).
func (m *morePager) prompt(d Document) bool {
	for {
		_, cols := m.term.Size()
		writePrompt(m.term, "", statusBar(m.promptText(d), cols))
		m.message = ""
		k, ok := <-m.keys
		if !ok {
			return false
		}
		h, known := moreHandlers[k]
		if !known {
			continue
		}
		switch h.Handle(m, d) {
		case moreQuit:
			writePrompt(m.term, "", "")
			return false
		case moreResume:
			writePrompt(m.term, "", "")
			return true
		}
	}
}

// promptText is --More--, with how far through once the whole text is
// read, and any message.
func (m *morePager) promptText(d Document) string {
	s := "--More--"
	if d.Done() {
		s += fmt.Sprintf("(%d%%)", percent(m.line, d.Lines()))
	}
	if m.message != "" {
		s += " " + m.message
	}
	return s
}

func (m *morePager) textRows() int {
	rows, _ := m.term.Size()
	return max(rows-1, 1)
}

func (m *morePager) printRow(row string) {
	_, _ = io.WriteString(m.term, row+clearToEnd+newline)
}

// skipTo moves to the next line from m.line matching pattern, printing
// "...skipping" as more does; false when no line read so far matches.
func (m *morePager) skipTo(d Document, pattern string) bool {
	re := compilePattern(pattern, false)
	for i := m.line; i < d.Lines(); i++ {
		if re.MatchString(d.Line(i)) {
			m.line, m.used = i, 1
			writePrompt(m.term, "", "...skipping"+newline)
			return true
		}
	}
	return false
}

// morePage prints a whole screen more.
type morePage struct{}

func (morePage) Handle(m *morePager, _ Document) moreNext {
	m.used = 0
	return moreResume
}

// moreLine prints one line more.
type moreLine struct{}

func (moreLine) Handle(m *morePager, _ Document) moreNext {
	m.used = m.textRows() - 1
	return moreResume
}

// moreHalf prints half a screen more.
type moreHalf struct{}

func (moreHalf) Handle(m *morePager, _ Document) moreNext {
	m.used = m.textRows() - m.textRows()/2
	return moreResume
}

type moreStop struct{}

func (moreStop) Handle(*morePager, Document) moreNext { return moreQuit }

// moreSearch asks for a pattern and skips ahead to its first line.
type moreSearch struct{}

func (moreSearch) Handle(m *morePager, d Document) moreNext {
	pattern, ok := askLine(m.keys, m.term, "/")
	switch {
	case !ok || pattern == "":
		return moreAsk
	case m.skipTo(d, pattern):
		return moreResume
	}
	m.message = "Pattern not found"
	return moreAsk
}

// moreWhere shows the number of the last line printed.
type moreWhere struct{}

func (moreWhere) Handle(m *morePager, _ Document) moreNext {
	m.message = fmt.Sprintf("line %d", m.line)
	return moreAsk
}

// moreHelpKey lists the keys in the prompt.
type moreHelpKey struct{}

func (moreHelpKey) Handle(m *morePager, _ Document) moreNext {
	m.message = strings.TrimSpace(moreHelp)
	return moreAsk
}
