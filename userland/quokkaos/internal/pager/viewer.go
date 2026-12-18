package pager

import "regexp"

// viewer is less: one document at a time on the whole screen, scrolled by
// whole lines from top.
type viewer struct {
	term     Terminal
	opts     Options
	docs     []Document
	cur      int // the document shown
	top      int // its first line on the screen
	keys     <-chan rune
	search   *regexp.Regexp // the last pattern, nil before the first search
	backward bool           // whether the last search went up
	message  string         // shown in the status line until the next key
	shown    int            // lines on the screen at the last draw
	full     bool           // whether the last draw filled every text row
}

// NewLess pages docs (at least one) full-screen, as less does.
func NewLess(term Terminal, docs []Document, o Options) Session {
	return &viewer{term: term, opts: o, docs: docs}
}

// Run pages until q, or until the terminal's input ends.
func (v *viewer) Run() error {
	v.keys = readKeys(v.term)
	v.loop()
	return nil
}

// loop draws, then redraws after every key, after the window changes and
// when arriving text changes what the screen would show.
func (v *viewer) loop() {
	v.draw()
	for {
		select {
		case k, ok := <-v.keys:
			if !ok || v.handle(k) {
				return
			}
		case <-v.doc().Changed():
			if v.full && !v.doc().Done() {
				continue
			}
		case <-v.opts.Redraw:
		}
		v.draw()
	}
}

// handle runs the key's command; keys without one do nothing.
func (v *viewer) handle(k rune) bool {
	v.message = ""
	if h, ok := lessHandlers[k]; ok {
		return h.Handle(v, k)
	}
	return false
}

func (v *viewer) doc() Document { return v.docs[v.cur] }

// textRows is the screen's height less the status line.
func (v *viewer) textRows() int {
	rows, _ := v.term.Size()
	return max(rows-1, 1)
}

// width is the columns a line has, after the line numbers.
func (v *viewer) width() int {
	_, cols := v.term.Size()
	if v.opts.LineNumbers {
		return max(cols-lineNumberWidth, 1)
	}
	return max(cols, 1)
}

// layout is line i's screen rows, search matches highlighted.
func (v *viewer) layout(i int) []string {
	line := v.doc().Line(i)
	var matches [][]int
	if v.search != nil {
		matches = v.search.FindAllStringIndex(line, -1)
	}
	return layoutLine(line, v.width(), v.opts.Chop, matches)
}

// rowsOf is how many screen rows line i takes.
func (v *viewer) rowsOf(i int) int {
	return len(layoutLine(v.doc().Line(i), v.width(), v.opts.Chop, nil))
}

// firstFitting is the first line of the screenful that ends at line end
// (exclusive): the furthest back the lines before end still fit. A line
// taller than the screen still gets the screen to itself.
func (v *viewer) firstFitting(end int) int {
	used, i := 0, end
	for i > 0 {
		used += v.rowsOf(i - 1)
		if used > v.textRows() {
			break
		}
		i--
	}
	return min(i, max(end-1, 0))
}

// scrollTo puts line at the top, no further down than the last screenful.
func (v *viewer) scrollTo(line int) {
	v.top = max(min(line, v.firstFitting(v.doc().Lines())), 0)
}

// linesFitting is how many whole lines from top fit on the screen, at least
// one.
func (v *viewer) linesFitting() int {
	used, n := 0, 0
	for i := v.top; i < v.doc().Lines(); i++ {
		if used += v.rowsOf(i); used > v.textRows() {
			break
		}
		n++
	}
	return max(n, 1)
}

// atEnd is whether the whole document is read and its last line is shown.
func (v *viewer) atEnd() bool {
	return v.doc().Done() && v.top+v.shown >= v.doc().Lines()
}

// showDocument switches to document i, from its top.
func (v *viewer) showDocument(i int) {
	if i < 0 || i >= len(v.docs) {
		v.message = "No more files"
		return
	}
	v.cur, v.top = i, 0
}

// find moves to the next line matching the search, after top going down or
// before it going up.
func (v *viewer) find(backward bool) {
	if v.search == nil {
		v.message = "No previous regular expression"
		return
	}
	step, i := 1, v.top+1
	if backward {
		step, i = -1, v.top-1
	}
	for ; i >= 0 && i < v.doc().Lines(); i += step {
		if v.search.MatchString(v.doc().Line(i)) {
			v.scrollTo(i)
			return
		}
	}
	v.message = "Pattern not found"
}
