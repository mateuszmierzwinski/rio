package console

import (
	"context"
	"time"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/lib/go/termkit/ui"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// Deps is what the console is built from. Everything in it is a port or a
// value; nothing in it is a concrete adapter, which is why the composition
// root is the only place that names one.
type Deps struct {
	Terminal Terminal
	// Dial makes a client for a board address. It is a factory rather than
	// a Board because the address can change while the console is running
	// (the Address command), and because a failed board is replaced by a
	// fresh client rather than reset.
	Dial  func(addr string) Board
	Clock Clock
	// Address is the board watched at start-up.
	Address string
	// Interval is how long after a good reading the next one is due.
	Interval time.Duration
	// Retry is how long to wait after a failed one.
	Retry Retry
	// Spawn runs work off the loop. A test passes a synchronous one so
	// that a poll finishes before the assertion; the binary leaves it nil
	// and gets a goroutine per attempt.
	Spawn func(work func())
	// Brand is what the window and the About box are titled.
	Brand string
	// Version is shown in the About box. It is shown to the person at the
	// keyboard and never put on the wire (Rule 28.3).
	Version string
}

// Retry is the reconnect policy.
//
// The board is a development machine on a bench: it gets power-cycled,
// reflashed and crashed, so being unreachable is ordinary rather than
// exceptional. The console therefore never stops trying — it only slows
// down, from First up to Max, and goes back to Interval the moment an
// answer arrives.
type Retry struct {
	First time.Duration
	Max   time.Duration
}

// link is everything the console knows about the board right now: the last
// snapshot, when it arrived, and — when the board is not answering — what
// it said and when the next attempt is due.
type link struct {
	snap proto.Snapshot
	// have says a snapshot has arrived at least once, so the one on screen
	// is a real reading rather than an empty struct.
	have bool
	// at is when that snapshot arrived, by the console's clock. The board
	// cannot say when it was taken: it has no real-time clock.
	at time.Time
	// err is the last failure's words, empty when the last attempt worked.
	err string
	// fails is how many attempts have failed in a row, which is what the
	// backoff grows with.
	fails int
	// next is when the next attempt is due.
	next time.Time
	// polling says an attempt is in flight, so the beat does not start a
	// second one.
	polling bool
	// attempts is every attempt since start-up, shown so that an operator
	// can tell a console that is retrying from one that has given up.
	attempts int
}

// app is the console. It is the Console port's implementation; everything
// that is not drawing lives here.
type app struct {
	deps  Deps
	ctx   context.Context
	board Board
	// address is the board being watched, which the Address command
	// changes.
	address string
	screen  *term.Screen
	// shown is the frame on the terminal, which the next one is compared
	// against so a redraw sends only what changed.
	shown *term.Screen
	menu  ui.MenuBar
	// dialog is what has the keyboard, and dialogAt names which command
	// put it there. prompt is the same widget as dialog when the dialog is
	// the address prompt — a widget is the toolkit's own value carrier, and
	// reading what was typed means holding it as what it is.
	dialog   ui.Dialog
	prompt   *ui.Prompt
	dialogAt string
	link     link
	// gen counts how many times the console has been pointed at a board.
	// An attempt carries the generation it started in, so a reply from a
	// board the console has since left is dropped rather than drawn.
	gen int
	// paused stops the beat from refreshing; a manual refresh still works.
	paused   bool
	status   string
	quit     bool
	posted   chan func()
	done     chan struct{}
	commands map[string]command
}

// Section is one group of metrics as the console draws them: a heading
// and the metrics under it, in the order the console wants rather than the
// order the daemon sent. It is exported because Sections answers with it,
// and a result nothing outside the package can name is a result nothing
// outside the package can use.
type Section struct {
	Title   string
	Metrics []proto.Metric
}

// group is a section's definition: its heading and the keys it claims.
type group struct {
	Title string
	Keys  []string
}

// The command names. They are shared by the menu items and the key table,
// so a key and a menu entry cannot drift into doing different things.
const (
	commandRefresh = "refresh"
	commandAddress = "address"
	commandPause   = "pause"
	commandAbout   = "about"
	commandQuit    = "quit"
	commandMenu    = "menu"
)

// beat is how often the loop wakes up when nothing is happening. It is
// short enough that an age and a countdown move smoothly and that a
// reconnect happens when it is due rather than up to a whole interval
// late; the redraw costs only the cells that changed.
const beat = 250 * time.Millisecond
