package console

import (
	"context"
	"time"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// Terminal is where the console is drawn and where its keys come from. It
// is the smallest useful part of termkit's terminal port — the console
// never lends the screen to another program — so a test satisfies it with
// a channel and a buffer.
type Terminal interface {
	// Events is the keys, mouse, pastes and resizes, in order. It is
	// closed when the terminal is gone.
	Events() <-chan term.Event
	// Size is how many columns and rows the terminal has now.
	Size() (w, h int)
	// Show writes the bytes of a frame.
	Show(frame []byte) error
}

// Board is one board's daemon, as the console sees it.
//
// There is deliberately no Connect and no Close. Every attempt is a whole
// request on a fresh connection, so "reconnecting" is just the next
// attempt succeeding — which is what makes a board that was power-cycled
// recover without anybody telling the console that it went away.
type Board interface {
	Snapshot(ctx context.Context) (proto.Snapshot, error)
}

// Clock is the console's own clock, which — unlike the board's — is a real
// one. It stamps when a snapshot arrived and decides when the next attempt
// is due, so a test drives both by advancing it rather than by sleeping.
type Clock interface {
	Now() time.Time
}

// Console is the application. New returns this rather than its struct, so
// the binary and the tests drive the same surface.
type Console interface {
	// Run is the loop: draw, wait for a key or the beat, act, draw again.
	// It returns when the user quits, the terminal goes away, or the
	// context ends.
	Run() error
	// Handle gives the console one terminal event.
	Handle(ev term.Event)
	// Tick is the beat: it refreshes when a refresh is due and redraws the
	// ages and the countdown.
	Tick()
	// Refresh asks the board now, cancelling any wait.
	Refresh()
	// Do runs a command by name — what a menu item and a function key both
	// come down to.
	Do(name string)
	// Paint draws one frame.
	Paint() error
	// Screen is the picture as last drawn, which is how a test reads what
	// the user would see.
	Screen() *term.Screen
	// Status is the message on the bottom line.
	Status() string
	// Address is the board being watched.
	Address() string
	// Quitting reports whether the user has left.
	Quitting() bool
	// Drain does the work other goroutines have posted and is waiting,
	// without blocking. Run calls it; a test calls it to settle.
	Drain()
}

// command is one thing the console can be asked to do, by a menu item or
// by a key. Every entry of the table is a named struct rather than a
// function value (Rule 6.3), so each one is testable on its own.
type command interface {
	run(a *app)
}
