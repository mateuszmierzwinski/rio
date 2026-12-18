package nanog

import "strings"

// saveKey (^O) asks for the name to write, the current one offered.
type saveKey struct{}

func (saveKey) Handle(e *Editor, _ key) bool {
	_ = e.writeOut()
	return false
}

// writeOut asks for a name and writes; false when cancelled or it failed.
func (e *Editor) writeOut() bool {
	name, ok := e.ask("File Name to Write: ", e.path)
	if !ok || name == "" {
		e.message = "Cancelled"
		return false
	}
	if err := e.files.Write(name, []byte(e.buf.text())); err != nil {
		e.message = "Error writing " + name + ": " + err.Error()
		return false
	}
	e.path, e.modified = name, false
	e.message = "Wrote " + itoa(len(e.buf.lines)) + " lines"
	return true
}

// exitKey (^X) leaves, asking first about unsaved changes.
type exitKey struct{}

func (exitKey) Handle(e *Editor, _ key) bool {
	if !e.modified {
		e.quit = true
		return true
	}
	switch e.askYesNo("Save modified buffer?  (Y)es  (N)o  ^C Cancel") {
	case 'y':
		e.quit = e.writeOut()
	case 'n':
		e.quit = true
	default:
		e.message = "Cancelled"
	}
	return e.quit
}

// searchKey (^W) finds the next occurrence, after the cursor, wrapping.
type searchKey struct{}

func (searchKey) Handle(e *Editor, _ key) bool {
	term, ok := e.ask("Search: ", string(e.search))
	if !ok || term == "" {
		e.message = "Cancelled"
		return false
	}
	e.search = []rune(term)
	at, found := e.buf.find(e.search, position{e.cur.row, e.cur.col + 1})
	if !found {
		e.message = "\"" + term + "\" not found"
		return false
	}
	if at == e.cur {
		e.message = "This is the only occurrence"
	}
	e.moveTo(at)
	return false
}

// helpKey (^G) shows the keys until one is pressed.
type helpKey struct{}

func (helpKey) Handle(e *Editor, _ key) bool {
	e.showHelp()
	_, _ = readKey(e.in)
	return false
}

// ask reads an answer on the status line: Enter accepts, ^C cancels.
func (e *Editor) ask(label, offered string) (string, bool) {
	p := &prompt{label: label, answer: []rune(offered)}
	for {
		e.draw(p)
		k, err := readKey(e.in)
		if err != nil || k.action == actCancel {
			return "", false
		}
		switch k.action {
		case actEnter:
			return strings.TrimSpace(string(p.answer)), true
		case actBackspace:
			if len(p.answer) > 0 {
				p.answer = p.answer[:len(p.answer)-1]
			}
		case actInsert:
			p.answer = append(p.answer, k.r)
		}
	}
}

// askYesNo waits for y, n or ^C and returns 'y', 'n' or 0.
func (e *Editor) askYesNo(label string) rune {
	p := &prompt{label: label}
	for {
		e.draw(p)
		k, err := readKey(e.in)
		if err != nil || k.action == actCancel {
			return 0
		}
		if k.action == actInsert && (k.r == 'y' || k.r == 'Y') {
			return 'y'
		}
		if k.action == actInsert && (k.r == 'n' || k.r == 'N') {
			return 'n'
		}
	}
}
