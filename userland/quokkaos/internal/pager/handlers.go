package pager

import "fmt"

// lessHandlers is less's key table, the keys GNU less has for each command.
// Read-only after init.
var lessHandlers = map[rune]keyHandler{
	'q': quitKey{}, 'Q': quitKey{}, ctrlC: quitKey{}, ':': colonKey{},
	'j': lineKey{by: 1}, 'e': lineKey{by: 1}, 0x05: lineKey{by: 1}, 0x0e: lineKey{by: 1},
	'\r': lineKey{by: 1}, '\n': lineKey{by: 1}, keyDown: lineKey{by: 1},
	'k': lineKey{by: -1}, 'y': lineKey{by: -1}, 0x19: lineKey{by: -1}, 0x10: lineKey{by: -1},
	0x0b: lineKey{by: -1}, keyUp: lineKey{by: -1},
	' ': pageKey{by: 1}, 'f': pageKey{by: 1}, 'z': pageKey{by: 1}, 0x06: pageKey{by: 1},
	0x16: pageKey{by: 1}, keyPageDown: pageKey{by: 1},
	'b': pageKey{by: -1}, 'w': pageKey{by: -1}, 0x02: pageKey{by: -1}, keyPageUp: pageKey{by: -1},
	'd': halfKey{by: 1}, 0x04: halfKey{by: 1}, 'u': halfKey{by: -1}, 0x15: halfKey{by: -1},
	'g': topKey{}, '<': topKey{}, keyHome: topKey{}, 'G': bottomKey{}, '>': bottomKey{}, keyEnd: bottomKey{},
	'/': searchKey{}, '?': searchKey{backward: true}, 'n': repeatKey{}, 'N': repeatKey{reverse: true},
	'h': helpKey{}, 'H': helpKey{}, '=': infoKey{}, ctrlG: infoKey{},
	'r': redrawKey{}, 'R': redrawKey{}, 0x0c: redrawKey{},
}

type quitKey struct{}

func (quitKey) Handle(*viewer, rune) bool { return true }

// lineKey scrolls by one line.
type lineKey struct{ by int }

func (h lineKey) Handle(v *viewer, _ rune) bool {
	v.scrollTo(v.top + h.by)
	return false
}

// pageKey scrolls a screenful: down to the first line not wholly shown, or
// up to where the lines before the top fill the screen.
type pageKey struct{ by int }

func (h pageKey) Handle(v *viewer, _ rune) bool {
	if h.by > 0 {
		v.scrollTo(v.top + v.linesFitting())
		return false
	}
	v.scrollTo(min(v.firstFitting(v.top), v.top-1))
	return false
}

// halfKey scrolls half a screen's lines.
type halfKey struct{ by int }

func (h halfKey) Handle(v *viewer, _ rune) bool {
	v.scrollTo(v.top + h.by*max(v.textRows()/2, 1))
	return false
}

type topKey struct{}

func (topKey) Handle(v *viewer, _ rune) bool {
	v.top = 0
	return false
}

// bottomKey goes to the last screenful read so far.
type bottomKey struct{}

func (bottomKey) Handle(v *viewer, _ rune) bool {
	v.scrollTo(v.doc().Lines())
	return false
}

// searchKey asks for a pattern and finds its next line; an empty answer
// searches again for the last one, the new way.
type searchKey struct{ backward bool }

func (h searchKey) Handle(v *viewer, k rune) bool {
	pattern, ok := v.ask(string(k))
	if !ok {
		return false
	}
	if pattern != "" {
		v.search = compilePattern(pattern, v.opts.IgnoreCase)
	}
	v.backward = h.backward
	v.find(h.backward)
	return false
}

// repeatKey searches again, the same way (n) or the other way (N).
type repeatKey struct{ reverse bool }

func (h repeatKey) Handle(v *viewer, _ rune) bool {
	v.find(v.backward != h.reverse)
	return false
}

// colonKey is the : commands: n and p for the next and previous file, q to
// quit.
type colonKey struct{}

func (colonKey) Handle(v *viewer, _ rune) bool {
	answer, ok := v.ask(":")
	switch {
	case !ok:
	case answer == "q":
		return true
	case answer == "n":
		v.showDocument(v.cur + 1)
	case answer == "p":
		v.showDocument(v.cur - 1)
	default:
		v.message = "Commands: :n next file, :p previous file, :q quit"
	}
	return false
}

// helpKey shows the keys, paged like any document, until q.
type helpKey struct{}

func (helpKey) Handle(v *viewer, _ rune) bool {
	help := &viewer{term: v.term, docs: []Document{NewTextDocument("HELP -- q to return", lessHelp)}, keys: v.keys}
	help.loop()
	return false
}

// infoKey names the file and the lines shown.
type infoKey struct{}

func (infoKey) Handle(v *viewer, _ rune) bool {
	v.message = fmt.Sprintf("%s (file %d of %d) %s", v.doc().Name(), v.cur+1, len(v.docs), v.position())
	return false
}

// redrawKey does nothing: every key redraws.
type redrawKey struct{}

func (redrawKey) Handle(*viewer, rune) bool { return false }
