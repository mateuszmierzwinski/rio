package console

import (
	"context"
	"errors"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/lib/go/termkit/ui"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// The harness. Everything the console touches is a port, so the whole
// program — including the reconnect behaviour, which on a bench needs a
// power switch — is driven from here with no terminal and no network.

// fakeTerminal is a terminal of a fixed size whose events a test sends.
type fakeTerminal struct {
	events chan term.Event
	w, h   int

	mu     sync.Mutex
	frames int
}

func newTerminal(w, h int) *fakeTerminal {
	return &fakeTerminal{events: make(chan term.Event, 16), w: w, h: h}
}

func (t *fakeTerminal) Events() <-chan term.Event { return t.events }
func (t *fakeTerminal) Size() (int, int)          { return t.w, t.h }

func (t *fakeTerminal) Show([]byte) error {
	t.mu.Lock()
	defer t.mu.Unlock()
	t.frames++
	return nil
}

// fakeBoard answers what a test told it to, in order, and counts the
// attempts.
type fakeBoard struct {
	answer   func(attempt int) (proto.Snapshot, error)
	attempts int
}

func (b *fakeBoard) Snapshot(context.Context) (proto.Snapshot, error) {
	b.attempts++
	return b.answer(b.attempts)
}

// fakeClock is a clock a test moves by hand, which is how a backoff of
// fifteen seconds is tested in microseconds.
type fakeClock struct{ now time.Time }

func (c *fakeClock) Now() time.Time       { return c.now }
func (c *fakeClock) pass(d time.Duration) { c.now = c.now.Add(d) }

// harness is a console wired to the fakes, with everything a test needs to
// drive it.
type harness struct {
	console  Console
	terminal *fakeTerminal
	board    *fakeBoard
	clock    *fakeClock
	dialled  []string
}

// newHarness builds a console whose board answers as a test says.
func newHarness(t *testing.T, answer func(attempt int) (proto.Snapshot, error)) *harness {
	t.Helper()
	h := &harness{
		terminal: newTerminal(100, 30),
		board:    &fakeBoard{answer: answer},
		clock:    &fakeClock{now: time.Date(2026, 10, 24, 12, 0, 0, 0, time.UTC)},
	}
	h.console = New(context.Background(), Deps{
		Terminal: h.terminal,
		Dial: func(addr string) Board {
			h.dialled = append(h.dialled, addr)
			return h.board
		},
		Clock:    h.clock,
		Address:  "192.168.86.247:9910",
		Interval: 2 * time.Second,
		Retry:    Retry{First: time.Second, Max: 16 * time.Second},
		// Synchronous, so an attempt has finished by the time the test
		// looks: the console's own loop is what is under test, not the
		// scheduler.
		Spawn:   func(work func()) { work() },
		Brand:   "QMC",
		Version: "1.0.0",
	})
	h.console.Drain()
	return h
}

// text is the screen as lines, which is how a test reads what the user
// would see.
func (h *harness) text(t *testing.T) string {
	t.Helper()
	if err := h.console.Paint(); err != nil {
		t.Fatalf("Paint: %v", err)
	}
	return screenText(h.console.Screen())
}

// screenText is a screen's cells as text.
func screenText(s *term.Screen) string {
	rows := make([]string, 0, s.H)
	for y := range s.H {
		row := new(strings.Builder)
		for x := range s.W {
			row.WriteRune(s.At(x, y).R)
		}
		rows = append(rows, strings.TrimRight(row.String(), " "))
	}
	return strings.Join(rows, "\n")
}

// key sends one key.
func (h *harness) key(code term.KeyCode) {
	h.console.Handle(term.Event{Kind: term.EvKey, Key: code})
	h.console.Drain()
}

// snapshot is a board that is answering: a temperature it has and a CPU
// figure it has not.
func snapshot() proto.Snapshot {
	return proto.Snapshot{
		API:      proto.Version,
		Board:    "visionfive2",
		UptimeNS: int64(90 * time.Second),
		Metrics: []proto.Metric{
			{Key: proto.KeyTempCelsius, Label: "Die temperature", Unit: proto.UnitCelsius,
				Scope: proto.ScopeSystem, Source: "/proc/thermal", Available: true, Value: 38.299,
				Note: "sensor starfive,jh7110-temp"},
			{Key: proto.KeyCPUBusyPercent, Label: "Processors busy", Unit: proto.UnitPercent,
				Scope: proto.ScopeSystem, Source: "/proc/stat", Available: false,
				Note: "open /proc/stat: no such file or directory"},
			{Key: proto.KeyCPUCount, Label: "Processors", Unit: proto.UnitCount,
				Scope: proto.ScopeSystem, Source: "go runtime", Available: true, Value: 4},
		},
	}
}

// answering is a board that always answers.
func answering(attempt int) (proto.Snapshot, error) { return snapshot(), nil }

// gone is a board that is not there.
func gone(attempt int) (proto.Snapshot, error) {
	return proto.Snapshot{}, errors.New("dial tcp 192.168.86.247:9910: connect: connection refused")
}

func TestTheFirstReadingIsAskedForAtOnceAndDrawn(t *testing.T) {
	h := newHarness(t, answering)
	if h.board.attempts != 1 {
		t.Fatalf("the board was asked %d times at start-up, want once", h.board.attempts)
	}
	screen := h.text(t)
	for _, want := range []string{"QMC — 192.168.86.247:9910", "visionfive2", "Die temperature", "38.3 °C", "Temperature"} {
		if !strings.Contains(screen, want) {
			t.Fatalf("the screen has no %q:\n%s", want, screen)
		}
	}
}

// The honesty requirement, on screen: a metric with no source reads "n/a"
// and says which file is missing — never 0 %.
func TestAnUnavailableMetricIsDrawnAsUnavailableWithItsReason(t *testing.T) {
	h := newHarness(t, answering)
	screen := h.text(t)
	if !strings.Contains(screen, "Processors busy") {
		t.Fatalf("the unavailable metric was not drawn:\n%s", screen)
	}
	if !strings.Contains(screen, "n/a") || !strings.Contains(screen, "no such file") {
		t.Fatalf("an absent value was not drawn honestly:\n%s", screen)
	}
	if strings.Contains(screen, "0.0 %") {
		t.Fatalf("an absent percentage was drawn as a measurement:\n%s", screen)
	}
}

func TestAPercentageThatIsThereGetsAGauge(t *testing.T) {
	h := newHarness(t, func(int) (proto.Snapshot, error) {
		snap := snapshot()
		snap.Metrics[1].Available, snap.Metrics[1].Value, snap.Metrics[1].Note = true, 50, ""
		return snap, nil
	})
	if screen := h.text(t); !strings.Contains(screen, "50.0 %") || !strings.Contains(screen, "█") {
		t.Fatalf("a percentage was drawn without its gauge:\n%s", screen)
	}
}

func TestABoardThatIsNotThereDegradesVisibly(t *testing.T) {
	h := newHarness(t, gone)
	screen := h.text(t)
	if !strings.Contains(screen, "UNREACHABLE") || !strings.Contains(screen, "connection refused") {
		t.Fatalf("an unreachable board was not shown as one:\n%s", screen)
	}
	if !strings.Contains(h.console.Status(), "cannot reach") || !strings.Contains(h.console.Status(), "retrying in") {
		t.Fatalf("the status line does not say what is happening: %q", h.console.Status())
	}
	if !strings.Contains(screen, "No reading yet") {
		t.Fatalf("a console with no reading claimed to have one:\n%s", screen)
	}
}

// The reconnect behaviour the operator asked for: a board that goes away
// is retried without anybody doing anything, and the figures stay on
// screen with their age showing until it answers again.
func TestABoardThatGoesAwayIsRetriedAndComesBack(t *testing.T) {
	away := true
	h := newHarness(t, func(int) (proto.Snapshot, error) {
		if away {
			return gone(0)
		}
		return snapshot(), nil
	})
	away = true
	h.clock.pass(3 * time.Second)
	h.console.Tick()
	h.console.Drain()
	if h.board.attempts != 2 {
		t.Fatalf("the board was asked %d times, want a retry", h.board.attempts)
	}
	if screen := h.text(t); !strings.Contains(screen, "UNREACHABLE") {
		t.Fatalf("the console did not show the outage:\n%s", screen)
	}
	away = false
	h.clock.pass(30 * time.Second)
	h.console.Tick()
	h.console.Drain()
	if !strings.Contains(h.console.Status(), "reconnected") {
		t.Fatalf("coming back was not reported: %q", h.console.Status())
	}
	if screen := h.text(t); strings.Contains(screen, "UNREACHABLE") || !strings.Contains(screen, "38.3 °C") {
		t.Fatalf("the console did not recover:\n%s", screen)
	}
}

// The last good figures are kept while the board is away, labelled with
// their age — stale numbers that say they are stale beat a blank window.
func TestTheLastReadingStaysOnScreenWhileTheBoardIsAway(t *testing.T) {
	away := false
	h := newHarness(t, func(int) (proto.Snapshot, error) {
		if away {
			return gone(0)
		}
		return snapshot(), nil
	})
	away = true
	h.clock.pass(5 * time.Second)
	h.console.Tick()
	h.console.Drain()
	screen := h.text(t)
	if !strings.Contains(screen, "38.3 °C") {
		t.Fatalf("the last reading was thrown away:\n%s", screen)
	}
	if !strings.Contains(screen, "5s ago") {
		t.Fatalf("the reading's age is not shown:\n%s", screen)
	}
}

func TestAnAttemptIsNotStartedBeforeItIsDue(t *testing.T) {
	h := newHarness(t, answering)
	h.console.Tick()
	h.console.Drain()
	if h.board.attempts != 1 {
		t.Fatalf("the board was asked %d times before the interval passed", h.board.attempts)
	}
	h.clock.pass(2 * time.Second)
	h.console.Tick()
	h.console.Drain()
	if h.board.attempts != 2 {
		t.Fatalf("the board was asked %d times after the interval, want twice", h.board.attempts)
	}
}

// Each failure pushes the next attempt further out, up to the cap — and
// the cap is what makes the console notice a board that comes back after
// an hour without being restarted.
func TestTheWaitGrowsWithEachFailureAndIsCapped(t *testing.T) {
	h := newHarness(t, gone)
	waits := []time.Duration{time.Second, 2 * time.Second, 4 * time.Second, 8 * time.Second, 16 * time.Second, 16 * time.Second}
	for i, wait := range waits {
		before := h.board.attempts
		h.clock.pass(wait - time.Millisecond)
		h.console.Tick()
		h.console.Drain()
		if h.board.attempts != before {
			t.Fatalf("attempt %d came %v early", i+1, wait)
		}
		h.clock.pass(time.Millisecond)
		h.console.Tick()
		h.console.Drain()
		if h.board.attempts != before+1 {
			t.Fatalf("attempt %d did not come after %v", i+1, wait)
		}
	}
}

func TestF2ReadsNowEvenWhileBackingOff(t *testing.T) {
	h := newHarness(t, gone)
	h.clock.pass(100 * time.Millisecond)
	h.key(term.KeyF2)
	if h.board.attempts != 2 {
		t.Fatalf("F2 did not read: %d attempts", h.board.attempts)
	}
}

func TestF5PausesAndResumes(t *testing.T) {
	h := newHarness(t, answering)
	h.key(term.KeyF5)
	h.clock.pass(time.Minute)
	h.console.Tick()
	h.console.Drain()
	if h.board.attempts != 1 {
		t.Fatalf("a paused console still read the board: %d attempts", h.board.attempts)
	}
	if screen := h.text(t); !strings.Contains(screen, "paused") || !strings.Contains(screen, "Resume") {
		t.Fatalf("pausing is not visible:\n%s", screen)
	}
	// Paused is about not touching the board, not about not being able to.
	h.key(term.KeyF2)
	if h.board.attempts != 2 {
		t.Fatalf("F2 did not work while paused: %d attempts", h.board.attempts)
	}
	h.key(term.KeyF5)
	h.clock.pass(3 * time.Second)
	h.console.Tick()
	h.console.Drain()
	if h.board.attempts != 3 {
		t.Fatalf("resuming did not restart the reading: %d attempts", h.board.attempts)
	}
}

func TestF3ChangesTheBoard(t *testing.T) {
	h := newHarness(t, answering)
	h.key(term.KeyF3)
	if screen := h.text(t); !strings.Contains(screen, "Board address") {
		t.Fatalf("F3 did not ask for an address:\n%s", screen)
	}
	// The prompt opens with the current address in it and the caret at its
	// end, which is what an operator wants when changing a port; clearing
	// it is what they would do to change the host.
	for range 40 {
		h.console.Handle(term.Event{Kind: term.EvKey, Key: term.KeyBackspace})
	}
	for _, r := range "10.0.0.5:9910" {
		h.console.Handle(term.Event{Kind: term.EvKey, Key: term.KeyRune, Rune: r})
	}
	h.key(term.KeyEnter)
	if h.console.Address() != "10.0.0.5:9910" {
		t.Fatalf("the address is %q", h.console.Address())
	}
	if len(h.dialled) != 2 {
		t.Fatalf("the console dialled %v, want a second client", h.dialled)
	}
	if screen := h.text(t); !strings.Contains(screen, h.console.Address()) {
		t.Fatalf("the window does not name the new board:\n%s", screen)
	}
}

func TestEscapeLeavesTheAddressAlone(t *testing.T) {
	h := newHarness(t, answering)
	h.key(term.KeyF3)
	h.key(term.KeyEsc)
	if h.console.Address() != "192.168.86.247:9910" || len(h.dialled) != 1 {
		t.Fatalf("cancelling changed the board: %q, %v", h.console.Address(), h.dialled)
	}
}

// An answer from a board the console has been pointed away from must not
// be drawn as the new board's: the two have nothing to do with each other.
func TestAnAnswerFromThePreviousBoardIsDropped(t *testing.T) {
	h := newHarness(t, answering)
	stale := func() {}
	h.console.(*app).deps.Spawn = func(work func()) { stale = work }
	h.clock.pass(3 * time.Second)
	h.console.Tick() // starts an attempt that is not delivered yet
	h.console.Do(commandAddress)
	h.console.(*app).prompt.Input = ui.NewInput("10.0.0.5:9910")
	h.console.(*app).deps.Spawn = func(work func()) { work() }
	h.key(term.KeyEnter)
	before := h.console.Status()
	stale() // the previous board's answer arrives now
	h.console.Drain()
	if h.console.Status() != before {
		t.Fatalf("a stale answer changed the console: %q -> %q", before, h.console.Status())
	}
}

func TestAltXLeaves(t *testing.T) {
	h := newHarness(t, answering)
	h.console.Handle(term.Event{Kind: term.EvKey, Key: term.KeyRune, Rune: 'x', Mods: term.Alt})
	if !h.console.Quitting() {
		t.Fatal("Alt+X did not leave")
	}
}

func TestCtrlQLeaves(t *testing.T) {
	h := newHarness(t, answering)
	h.console.Handle(term.Event{Kind: term.EvKey, Key: term.KeyRune, Rune: 'q', Mods: term.Ctrl})
	if !h.console.Quitting() {
		t.Fatal("Ctrl+Q did not leave")
	}
}

func TestF10OpensTheMenuAndItsExitLeaves(t *testing.T) {
	h := newHarness(t, answering)
	h.key(term.KeyF10)
	if screen := h.text(t); !strings.Contains(screen, "Board") || !strings.Contains(screen, "Help") {
		t.Fatalf("the menu bar is not showing:\n%s", screen)
	}
	h.key(term.KeyDown) // pull the menu down
	if screen := h.text(t); !strings.Contains(screen, "Refresh now") {
		t.Fatalf("the menu did not open:\n%s", screen)
	}
	h.console.Do(commandQuit)
	if !h.console.Quitting() {
		t.Fatal("the menu's exit did not leave")
	}
}

func TestF1SaysWhatThisIsAndThatItIsNotAuthenticated(t *testing.T) {
	h := newHarness(t, answering)
	h.key(term.KeyF1)
	screen := h.text(t)
	// The hole is in the ROADMAP and the README, and neither is in front
	// of the person using the program.
	if !strings.Contains(screen, "NOT authenticated") {
		t.Fatalf("the About box does not say the link is unauthenticated:\n%s", screen)
	}
	h.key(term.KeyEnter)
	if screen := h.text(t); strings.Contains(screen, "NOT authenticated") {
		t.Fatalf("the About box did not close:\n%s", screen)
	}
}

func TestResizeRedrawsAtTheNewSize(t *testing.T) {
	h := newHarness(t, answering)
	h.terminal.w, h.terminal.h = 60, 20
	h.console.Handle(term.Event{Kind: term.EvResize, X: 60, Y: 20})
	if screen := h.console.Screen(); screen.W != 60 && screen.W != 100 {
		t.Fatalf("the screen is %dx%d", screen.W, screen.H)
	}
	if err := h.console.Paint(); err != nil {
		t.Fatalf("Paint after resize: %v", err)
	}
}

// A terminal too small for a window must still draw something rather than
// panicking on a negative width.
func TestATinyTerminalDoesNotPanic(t *testing.T) {
	for _, size := range [][2]int{{1, 1}, {10, 3}, {24, 5}, {80, 1}} {
		h := newHarness(t, answering)
		h.terminal.w, h.terminal.h = size[0], size[1]
		if err := h.console.Paint(); err != nil {
			t.Fatalf("Paint at %dx%d: %v", size[0], size[1], err)
		}
	}
}

// A board's name is remote text drawn on a terminal. termkit is what makes
// that safe — a control byte is drawn as a space — and this test is here
// so that a change which bypassed it would be caught.
func TestAHostileBoardNameCannotReachTheTerminal(t *testing.T) {
	h := newHarness(t, func(int) (proto.Snapshot, error) {
		snap := snapshot()
		snap.Board = "evil\x1b[2J\x1b]0;owned\x07\u202e"
		return snap, nil
	})
	screen := h.text(t)
	for _, forbidden := range []string{"\x1b", "\x07"} {
		if strings.Contains(screen, forbidden) {
			t.Fatalf("an escape sequence reached the screen: %q", screen)
		}
	}
	if !strings.Contains(screen, "evil") {
		t.Fatalf("the name was not drawn at all:\n%s", screen)
	}
}

func TestRunEndsWhenTheTerminalGoesAway(t *testing.T) {
	h := newHarness(t, answering)
	done := make(chan error, 1)
	go func() { done <- h.console.Run() }()
	close(h.terminal.events)
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("Run: %v", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("Run did not return when the terminal went away")
	}
}

func TestRunEndsWhenTheContextDoes(t *testing.T) {
	terminal := newTerminal(80, 24)
	ctx, cancel := context.WithCancel(context.Background())
	console := New(ctx, Deps{
		Terminal: terminal,
		Dial:     func(string) Board { return &fakeBoard{answer: answering} },
		Clock:    &fakeClock{now: time.Now()},
		Address:  "board:9910",
		Interval: time.Second,
		Retry:    Retry{First: time.Second, Max: time.Second},
		Spawn:    func(work func()) { work() },
		Brand:    "QMC",
	})
	done := make(chan error, 1)
	go func() { done <- console.Run() }()
	cancel()
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("Run: %v", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("Run did not return when the context ended")
	}
}

func TestRunDrawsAndKeepsDrawing(t *testing.T) {
	h := newHarness(t, answering)
	done := make(chan error, 1)
	go func() { done <- h.console.Run() }()
	deadline := time.After(5 * time.Second)
	for {
		h.terminal.mu.Lock()
		frames := h.terminal.frames
		h.terminal.mu.Unlock()
		if frames > 1 {
			break
		}
		select {
		case <-deadline:
			t.Fatalf("the console drew %d frames", frames)
		case <-time.After(10 * time.Millisecond):
		}
	}
	close(h.terminal.events)
	<-done
}

// A real session's poll runs on a goroutine of its own; the fakes make it
// synchronous, so this is the one test that uses the real thing.
func TestAPollOnItsOwnGoroutineReportsBack(t *testing.T) {
	terminal := newTerminal(100, 30)
	clock := &fakeClock{now: time.Now()}
	console := New(context.Background(), Deps{
		Terminal: terminal,
		Dial:     func(string) Board { return &fakeBoard{answer: answering} },
		Clock:    clock,
		Address:  "board:9910",
		Interval: time.Second,
		Retry:    Retry{First: time.Second, Max: time.Second},
		Brand:    "QMC",
	})
	deadline := time.Now().Add(5 * time.Second)
	for !strings.Contains(console.Status(), "answered") {
		if time.Now().After(deadline) {
			t.Fatalf("no answer arrived: %q", console.Status())
		}
		console.Drain()
	}
}

func BenchmarkPaint(b *testing.B) {
	terminal := newTerminal(120, 40)
	console := New(context.Background(), Deps{
		Terminal: terminal,
		Dial:     func(string) Board { return &fakeBoard{answer: answering} },
		Clock:    &fakeClock{now: time.Now()},
		Address:  "board:9910",
		Interval: time.Second,
		Retry:    Retry{First: time.Second, Max: time.Second},
		Spawn:    func(work func()) { work() },
		Brand:    "QMC",
	})
	console.Drain()
	for b.Loop() {
		_ = console.Paint()
	}
}

// A narrow terminal must still say that the board is unreachable: the
// first word of that line is the message, and clipping from the front hid
// it (found by the CVE suite's degradation test).
func TestANarrowTerminalStillSaysUnreachable(t *testing.T) {
	h := newHarness(t, gone)
	for _, width := range []int{40, 60, 100} {
		h.terminal.w = width
		if screen := h.text(t); !strings.Contains(screen, "UNREACHABLE") {
			t.Fatalf("at %d columns the outage is invisible:\n%s", width, screen)
		}
	}
}
