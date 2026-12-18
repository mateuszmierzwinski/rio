package console

import (
	"strconv"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/lib/go/termkit/ui"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// The picture. Everything here draws and decides nothing: what to show has
// already been settled by the time a frame is built.

// The styles, named for what they mean rather than for their colours.
// They are termkit's desktop palette where one fits and a local variant
// where it does not — ui.Fault underlines, which is right for a squiggle
// under code and wrong for a number.
var (
	headingStyle = ui.Declared
	labelStyle   = ui.Keyword
	valueStyle   = ui.Text
	noteStyle    = ui.Comment
	missingStyle = term.Style{Fg: term.BrightRed, Bg: term.Blue}
	staleStyle   = term.Style{Fg: term.Yellow, Bg: term.Blue}
)

// The column widths of a metric row. They are fixed rather than measured
// so that the numbers line up between sections, which is most of what
// makes a table of figures readable.
const (
	labelWidth = 26
	valueWidth = 12
	gaugeWidth = 22
)

// Paint draws one frame and sends the terminal only what changed.
func (a *app) Paint() error {
	w, h := a.deps.Terminal.Size()
	a.screen = term.NewScreen(w, h)
	a.draw()
	frame := term.Render(a.shown, a.screen)
	a.shown = a.screen.Clone()
	return a.deps.Terminal.Show(frame)
}

// draw builds the whole picture: the desktop, the window, the menu bar on
// top of it, the status line, and a dialog over everything.
func (a *app) draw() {
	s := a.screen
	ui.Backdrop(s, term.Rect{W: s.W, H: s.H})
	s.CursorOn = false
	a.drawWindow(a.windowRect())
	a.menu.Draw(s)
	ui.Status(s, hints(a.paused), a.status)
	if a.dialog != nil {
		a.dialog.Draw(s)
	}
}

// windowRect is where the board's window goes: the whole desktop but for
// the menu bar above it and the status line below, with a margin for the
// shadow.
func (a *app) windowRect() term.Rect {
	return term.Rect{X: 1, Y: 1, W: max(a.screen.W-2, 0), H: max(a.screen.H-3, 0)}
}

// drawWindow draws the board's window, or nothing at all when the terminal
// is too small to hold one — a frame with no room inside it is noise.
func (a *app) drawWindow(r term.Rect) {
	if r.W < 24 || r.H < 5 {
		return
	}
	ui.Shadow(a.screen, r)
	title := ui.Title{Name: a.deps.Brand + " — " + a.address, Active: a.dialog == nil, Foot: a.foot()}
	ui.Window(a.screen, r, title, valueStyle)
	inside := term.Rect{X: r.X + 2, Y: r.Y + 1, W: r.W - 4, H: r.H - 2}
	y := a.drawSections(inside, a.drawHeader(inside))
	if a.link.have {
		a.drawProcesses(inside, y)
	}
}

// drawHeader draws what is true of the whole board — which machine, when
// it was last heard from, and, when it is not answering, that it is not —
// and answers the row the metrics start on.
func (a *app) drawHeader(r term.Rect) int {
	s := a.screen
	s.Text(r.X, r.Y, ui.Clip("Board: "+a.boardName(), r.W), labelStyle, r.W)
	right := a.readAt()
	s.Text(r.X+max(r.W-len([]rune(right)), 0), r.Y, right, a.readStyle(), r.W)
	if a.link.err == "" {
		return r.Y + 2
	}
	s.Text(r.X, r.Y+1, ClipHead("UNREACHABLE: "+a.link.err, r.W), missingStyle, r.W)
	return r.Y + 3
}

// drawSections draws the metrics, in groups, until the window runs out of
// rows, and answers the next free row. A console that has never had a
// reading says so rather than drawing an empty table.
func (a *app) drawSections(r term.Rect, y int) int {
	bottom := r.Y + r.H
	if !a.link.have {
		a.screen.Text(r.X, y, "No reading yet — the board has not answered.", noteStyle, r.W)
		return y + 1
	}
	for _, sec := range Sections(a.link.snap) {
		if y >= bottom {
			return y
		}
		a.screen.Text(r.X, y, sec.Title, headingStyle, r.W)
		y++
		y = a.drawRows(r, y, bottom, sec.Metrics)
	}
	return y
}

// drawProcesses draws the process table under the metrics: its heading,
// then either why there is none or the rows that fit. Rows that do not fit
// are counted on the last line rather than silently cut off.
func (a *app) drawProcesses(r term.Rect, y int) {
	bottom := r.Y + r.H
	if y >= bottom {
		return
	}
	snap := a.link.snap
	a.screen.Text(r.X, y, ProcessesTitle(snap), headingStyle, r.W)
	if why := ProcessesAbsence(snap); why != "" {
		a.text(r, y+1, bottom, "  "+why, missingStyle)
		return
	}
	a.text(r, y+1, bottom, ProcessHeader(), labelStyle)
	a.drawProcessRows(r, y+2, bottom, snap.Processes)
}

// drawProcessRows draws as many processes as fit, keeping the last row for
// "… N more" when they do not all fit.
func (a *app) drawProcessRows(r term.Rect, y, bottom int, list []proto.Process) {
	for i, p := range list {
		if y >= bottom {
			return
		}
		if y == bottom-1 && i < len(list)-1 {
			a.text(r, y, bottom, "  … "+strconv.Itoa(len(list)-i)+" more — enlarge the window", noteStyle)
			return
		}
		a.text(r, y, bottom, ProcessLine(p), valueStyle)
		y++
	}
}

// text draws one line clipped to the window, when the row is inside it.
func (a *app) text(r term.Rect, y, bottom int, line string, style term.Style) {
	if y < bottom {
		a.screen.Text(r.X, y, ClipHead(line, r.W), style, r.W)
	}
}

// drawRows draws a section's metrics and answers the next free row.
func (a *app) drawRows(r term.Rect, y, bottom int, rows []proto.Metric) int {
	for _, m := range rows {
		if y >= bottom {
			return y
		}
		a.drawRow(r, y, m)
		y++
	}
	return y
}

// drawRow draws one metric: its label, its value, then either a gauge or
// the note.
func (a *app) drawRow(r term.Rect, y int, m proto.Metric) {
	style := valueStyle
	if !m.Available {
		style = missingStyle
	}
	a.screen.Text(r.X+2, y, ui.Clip(m.Label, labelWidth), labelStyle, labelWidth)
	a.screen.Text(r.X+3+labelWidth, y, FormatValue(m), style, valueWidth)
	a.drawTail(r, y, m)
}

// drawTail is what follows a value: a gauge for a percentage, and
// otherwise the note — which for an unavailable metric is the reason there
// is no number, and is the whole point of drawing the row at all.
func (a *app) drawTail(r term.Rect, y int, m proto.Metric) {
	x := r.X + 4 + labelWidth + valueWidth
	room := r.X + r.W - x
	if room < 4 {
		return
	}
	if m.Available && m.Unit == proto.UnitPercent {
		a.screen.Text(x, y, Bar(min(room, gaugeWidth), m.Value), valueStyle, room)
		return
	}
	a.screen.Text(x, y, ui.Clip(tailText(m), room), noteStyle, room)
}

// tailText is the note a row carries: where the number came from, or why
// there is none.
func tailText(m proto.Metric) string {
	if !m.Available {
		return m.Source + ": " + m.Note
	}
	if m.Note == "" {
		return m.Source
	}
	return m.Note
}

// boardName is what the daemon calls its machine, or a dash before the
// first reading.
//
// It is remote text drawn on a terminal, which termkit already makes safe
// — a control byte is drawn as a space and a bidirectional override as a
// mark, so a hostile name cannot move the cursor or reorder the line. The
// clip is for the layout, not for the safety.
func (a *app) boardName() string {
	if !a.link.have || a.link.snap.Board == "" {
		return "—"
	}
	return a.link.snap.Board
}

// readAt is the right-hand half of the header: how old the figures are and
// how long the daemon has been up.
func (a *app) readAt() string {
	if !a.link.have {
		return "no reading yet"
	}
	return "read " + Age(a.deps.Clock.Now(), a.link.at) +
		" · daemon up " + Short(uptimeOf(a.link.snap))
}

// readStyle draws the age in warning colours once the figures are stale:
// either the board is not answering, or an answer is overdue. Stale
// figures that look fresh are the one failure a management console must
// not have.
func (a *app) readStyle() term.Style {
	if !a.link.have {
		return noteStyle
	}
	if a.link.err != "" || a.deps.Clock.Now().Sub(a.link.at) > 3*a.deps.Interval {
		return staleStyle
	}
	return valueStyle
}

// foot is the window's bottom edge: what the console is doing next.
func (a *app) foot() string {
	switch {
	case a.paused:
		return "paused"
	case a.link.err != "":
		return "retrying in " + Short(a.link.next.Sub(a.deps.Clock.Now())) +
			" · attempt " + strconv.Itoa(a.link.attempts)
	case a.link.polling:
		return "reading…"
	}
	return "every " + Short(a.deps.Interval)
}

// hints are the keys named on the status line.
func hints(paused bool) []ui.Hint {
	resume := "Pause"
	if paused {
		resume = "Resume"
	}
	return []ui.Hint{
		{Key: "F2", Label: "Refresh"},
		{Key: "F3", Label: "Board"},
		{Key: "F5", Label: resume},
		{Key: "F10", Label: "Menu"},
		{Key: "Alt+X", Label: "Exit"},
	}
}
