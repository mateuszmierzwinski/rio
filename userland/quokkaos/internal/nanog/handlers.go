package nanog

// editHandlers is the key table for the text. Read-only after init.
var editHandlers = map[action]keyHandler{
	actInsert: insertKey{}, actEnter: enterKey{}, actTab: insertKey{tab: true},
	actBackspace: backspaceKey{}, actDelete: deleteKey{},
	actLeft: stepKey{by: -1}, actRight: stepKey{by: 1}, actUp: lineKey{by: -1}, actDown: lineKey{by: 1},
	actHome: homeKey{}, actEnd: endKey{}, actPageUp: pageKey{by: -1}, actPageDown: pageKey{by: 1},
	actCut: cutKey{}, actPaste: pasteKey{}, actSave: saveKey{}, actExit: exitKey{},
	actSearch: searchKey{}, actHelp: helpKey{}, actPosition: positionKey{}, actCancel: positionKey{},
	actIgnore: ignoreKey{},
}

type insertKey struct{ tab bool }

func (h insertKey) Handle(e *Editor, k key) bool {
	r := k.r
	if h.tab {
		r = '\t'
	}
	e.changed(e.buf.insert(e.cur, r))
	return false
}

type enterKey struct{}

func (enterKey) Handle(e *Editor, _ key) bool {
	e.changed(e.buf.split(e.cur))
	return false
}

type backspaceKey struct{}

func (backspaceKey) Handle(e *Editor, _ key) bool {
	if e.cur != (position{}) {
		e.changed(e.buf.backspace(e.cur))
	}
	return false
}

type deleteKey struct{}

func (deleteKey) Handle(e *Editor, _ key) bool {
	last := len(e.buf.lines) - 1
	if e.cur.row < last || e.cur.col < len(e.buf.lines[last]) {
		e.buf.remove(e.cur)
		e.changed(e.cur)
	}
	return false
}

// stepKey moves one rune, across line ends.
type stepKey struct{ by int }

func (s stepKey) Handle(e *Editor, _ key) bool {
	p := e.cur
	p.col += s.by
	switch {
	case p.col < 0 && p.row > 0:
		p = position{p.row - 1, len(e.buf.lines[p.row-1])}
	case p.col > len(e.buf.lines[p.row]) && p.row+1 < len(e.buf.lines):
		p = position{p.row + 1, 0}
	}
	e.moveTo(p)
	return false
}

// lineKey moves one line up or down.
type lineKey struct{ by int }

func (l lineKey) Handle(e *Editor, _ key) bool {
	e.moveRow(e.cur.row + l.by)
	return false
}

// pageKey moves a screen up or down.
type pageKey struct{ by int }

func (p pageKey) Handle(e *Editor, _ key) bool {
	step := p.by * max(1, e.textRows()-2)
	e.top = max(0, min(e.top+step, len(e.buf.lines)-1))
	e.moveRow(e.cur.row + step)
	return false
}

type homeKey struct{}

func (homeKey) Handle(e *Editor, _ key) bool {
	e.moveTo(position{e.cur.row, 0})
	return false
}

type endKey struct{}

func (endKey) Handle(e *Editor, _ key) bool {
	e.moveTo(position{e.cur.row, len(e.buf.lines[e.cur.row])})
	return false
}

// cutKey (^K) cuts the line; cuts in a row gather into one paste.
type cutKey struct{}

func (cutKey) Handle(e *Editor, _ key) bool {
	if !e.cutting {
		e.cut = nil
	}
	e.cut = append(e.cut, e.buf.cutLine(e.cur.row))
	e.changed(position{e.cur.row, 0})
	return false
}

// pasteKey (^U) puts the cut lines back above the cursor's line.
type pasteKey struct{}

func (pasteKey) Handle(e *Editor, _ key) bool {
	if len(e.cut) == 0 {
		e.message = "Cutbuffer is empty"
		return false
	}
	e.changed(position{e.buf.pasteLines(e.cur.row, e.cut), 0})
	return false
}

type positionKey struct{}

func (positionKey) Handle(e *Editor, _ key) bool {
	n := len(e.buf.lines)
	e.message = "line " + itoa(e.cur.row+1) + "/" + itoa(n) + " (" + itoa(percent(e.cur.row+1, n)) +
		"%), col " + itoa(e.cur.col+1) + "/" + itoa(len(e.buf.lines[e.cur.row])+1)
	return false
}

type ignoreKey struct{}

func (ignoreKey) Handle(*Editor, key) bool { return false }
