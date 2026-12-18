// Package console is QMC itself: the text-mode management console, drawn
// with the monorepo's own termkit widgets so that it looks and behaves like
// Lazurite — a grey menu bar, a framed blue window, a status line of keys.
//
// It is the core of the host half and knows nothing about HTTP: it is
// given a Board port and a Terminal port and does the rest. That is what
// makes the reconnect behaviour testable, because a board that goes away
// is a port that returns an error rather than a bench power switch.
package console

import (
	"context"
	"strings"
	"time"
	"unicode"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/lib/go/termkit/ui"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// New builds the console and asks the board for its first reading. The
// context is its lifetime: when it ends, Run returns.
func New(ctx context.Context, deps Deps) Console {
	a := &app{
		deps: deps, ctx: ctx, address: deps.Address,
		// 16: a poll posts one piece of work, and the loop drains after
		// every event — the buffer is slack, not a queue.
		posted:   make(chan func(), 16),
		done:     make(chan struct{}),
		menu:     ui.MenuBar{Menus: menus()},
		commands: commands(),
	}
	a.board = deps.Dial(a.address)
	w, h := deps.Terminal.Size()
	a.screen = term.NewScreen(w, h)
	a.status = "watching " + a.address
	a.Refresh()
	return a
}

// Run is the loop: draw, wait for a key, the beat, or work a poll posted
// back, act, draw again.
func (a *app) Run() error {
	defer close(a.done)
	ticker := time.NewTicker(beat)
	defer ticker.Stop()
	for !a.quit {
		if err := a.Paint(); err != nil {
			return err
		}
		select {
		case ev, ok := <-a.deps.Terminal.Events():
			if !ok {
				return nil
			}
			a.Handle(ev)
		case <-ticker.C:
			a.Tick()
		case work := <-a.posted:
			work()
		case <-a.ctx.Done():
			return nil
		}
		a.Drain()
	}
	return nil
}

// Tick is the beat. It starts the next attempt when one is due — which is
// the whole of the reconnect mechanism: a board that went away is retried
// because the next attempt comes round, not because anything noticed it
// leaving.
func (a *app) Tick() {
	if a.paused || a.link.polling {
		return
	}
	if !a.deps.Clock.Now().Before(a.link.next) {
		a.Refresh()
	}
}

// Refresh asks the board for a snapshot, off the loop.
//
// Goroutine ownership (Rule 20.6): one goroutine per attempt, started
// here. It ends when the board answers or the client's own timeout
// expires, it touches no console state, and it reports back through post —
// so the loop stays the only writer. `polling` keeps there from being two
// at once, and the generation it carries means an answer from a board the
// console has since been pointed away from is dropped rather than drawn.
func (a *app) Refresh() {
	if a.link.polling {
		return
	}
	a.link.polling, a.link.attempts = true, a.link.attempts+1
	board, ctx, gen := a.board, a.ctx, a.gen
	a.spawn(func() {
		snap, err := board.Snapshot(ctx)
		a.post(func() { a.arrived(gen, snap, err) })
	})
}

// arrived takes one attempt's result, on the loop.
func (a *app) arrived(gen int, snap proto.Snapshot, err error) {
	if gen != a.gen {
		return
	}
	a.link.polling = false
	now := a.deps.Clock.Now()
	if err != nil {
		a.failed(now, err)
		return
	}
	a.succeeded(now, snap)
}

// succeeded records a reading and schedules the next one an interval away.
// It says "reconnected" when the previous attempt had failed: that the
// board came back is news, and a status line that only ever says
// "answered" buries it.
func (a *app) succeeded(now time.Time, snap proto.Snapshot) {
	recovered := a.link.fails > 0
	a.link = link{snap: snap, have: true, at: now, next: now.Add(a.deps.Interval), attempts: a.link.attempts}
	a.status = a.address + " answered"
	if recovered {
		a.status = "reconnected to " + a.address
	}
}

// failed records a failure and schedules the next attempt, further out
// each time up to the cap. The last good snapshot is kept on screen with
// its age showing, because stale figures labelled stale are worth more
// than a blank window.
func (a *app) failed(now time.Time, err error) {
	a.link.fails++
	a.link.err = oneLine(err.Error())
	wait := Backoff(a.link.fails, a.deps.Retry)
	a.link.next = now.Add(wait)
	a.status = "cannot reach " + a.address + ": " + a.link.err + " — retrying in " + Short(wait)
}

// Handle gives the console one event.
func (a *app) Handle(ev term.Event) {
	switch {
	case ev.Kind == term.EvResize:
		a.resize(ev.X, ev.Y)
	case a.dialog != nil:
		a.dialogKey(ev)
	case ev.Kind == term.EvMouse:
		a.mouse(ev)
	case a.menu.Active:
		a.Do(a.menu.Key(ev))
	default:
		a.key(ev)
	}
}

// resize redraws at a new size, from scratch: the previous frame is of
// another shape, so nothing can be compared against it.
func (a *app) resize(w, h int) {
	a.screen, a.shown = term.NewScreen(w, h), nil
}

// key is a key pressed with no menu open and no dialog up.
func (a *app) key(ev term.Event) {
	if name, ok := keyCommands[ev.Key]; ok {
		a.Do(name)
		return
	}
	if ev.Key != term.KeyRune {
		return
	}
	switch {
	case ev.Mods&term.Alt != 0:
		a.altKey(ev.Rune)
	case ev.Mods&term.Ctrl != 0 && (ev.Rune == 'q' || ev.Rune == 'c'):
		a.Do(commandQuit)
	}
}

// altKey is Alt with a letter: X leaves, and anything else pulls down the
// menu whose title carries that letter.
func (a *app) altKey(r rune) {
	if unicode.ToLower(r) == 'x' {
		a.Do(commandQuit)
		return
	}
	a.menu.Pull(r)
}

// mouse is a press: the menu bar's, or nothing. There is nothing else to
// click on yet — the window shows numbers and has no controls.
func (a *app) mouse(ev term.Event) {
	if ev.Button != term.MouseLeft {
		return
	}
	if name, handled := a.menu.Click(a.screen, ev.X, ev.Y); handled {
		a.Do(name)
	}
}

// dialogKey gives the dialog a key and acts on what it answers.
func (a *app) dialogKey(ev term.Event) {
	switch a.dialog.Key(ev) {
	case ui.Accepted:
		a.accept()
	case ui.Rejected, ui.Cancelled:
		a.closeDialog()
	case ui.Pending:
	}
}

// accept takes what a dialog was answered with. Only the address dialog
// has an answer worth taking.
func (a *app) accept() {
	if a.dialogAt == commandAddress && a.prompt != nil {
		a.connect(strings.TrimSpace(a.prompt.Input.String()))
	}
	a.closeDialog()
}

// closeDialog puts the dialog away and gives the keyboard back.
func (a *app) closeDialog() {
	a.dialog, a.prompt, a.dialogAt = nil, nil, ""
}

// connect points the console at another board: a fresh client, the link
// forgotten, an attempt at once, and a new generation so that an answer
// still in flight from the previous board is dropped rather than drawn as
// this one's.
func (a *app) connect(addr string) {
	if addr == "" {
		return
	}
	a.gen++
	a.address, a.board = addr, a.deps.Dial(addr)
	a.link = link{}
	a.status = "watching " + addr
	a.Refresh()
}

// Do runs a command by name. An unknown name does nothing: a menu with no
// command on an item is how a separator is written.
func (a *app) Do(name string) {
	if cmd, ok := a.commands[name]; ok {
		cmd.run(a)
	}
}

// Status is the message on the bottom line.
func (a *app) Status() string { return a.status }

// Address is the board being watched.
func (a *app) Address() string { return a.address }

// Quitting reports whether the user has left.
func (a *app) Quitting() bool { return a.quit }

// Screen is the picture as last drawn.
func (a *app) Screen() *term.Screen { return a.screen }

// spawn runs work off the loop: the injected runner when there is one — a
// test's, which runs it at once — and otherwise a goroutine.
func (a *app) spawn(work func()) {
	if a.deps.Spawn != nil {
		a.deps.Spawn(work)
		return
	}
	go work()
}

// post hands work to the loop from another goroutine. Work posted after
// the loop has ended is dropped: the console is gone and nothing would
// draw it.
func (a *app) post(work func()) {
	select {
	case a.posted <- work:
	case <-a.done:
	}
}

// Drain does the work that has been posted and is waiting, without
// blocking.
func (a *app) Drain() {
	for {
		select {
		case work := <-a.posted:
			work()
		default:
			return
		}
	}
}
