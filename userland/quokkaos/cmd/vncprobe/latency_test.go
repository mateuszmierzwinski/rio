package main

import (
	"errors"
	"testing"
	"time"
)

// changingScreen is a framebuffer whose bytes change `after` reads following
// a key (never when after is negative).
type changingScreen struct {
	reads int
	sent  bool
	after int
}

func (c *changingScreen) ReadAt(p []byte, _ int64) (int, error) {
	if c.sent {
		c.reads++
	}
	for i := range p {
		p[i] = 0
	}
	if c.sent && c.after >= 0 && c.reads > c.after {
		p[0] = 1
	}
	return len(p), nil
}

// TestAKeyIsTimedUntilTheScreenChanges checks the time is from the key to
// the first changed read, and that a key's failure is passed on.
func TestAKeyIsTimedUntilTheScreenChanges(t *testing.T) {
	screen := &changingScreen{after: 3}
	k := keyToPixel{fb: screen, stride: 64, rows: 2, bytes: 16, send: func(uint32) error { screen.sent = true; return nil }}
	most, least, err := k.once('a')
	if err != nil || least <= 0 || most < least || most > time.Second || screen.reads != 4 {
		t.Fatalf("took %v to %v after %d reads: %v", least, most, screen.reads, err)
	}
	failing := errors.New("no server")
	k.send = func(uint32) error { return failing }
	if _, _, err := k.once('a'); !errors.Is(err, failing) {
		t.Fatalf("a failed key: %v", err)
	}
}

// TestTheSummaryIsTheAverageAndTheWorst checks summarize, and that no
// presses give zeroes.
func TestTheSummaryIsTheAverageAndTheWorst(t *testing.T) {
	s := summarize([]time.Duration{10 * time.Millisecond, 30 * time.Millisecond, 20 * time.Millisecond})
	if s.presses != 3 || s.average != 20*time.Millisecond || s.worst != 30*time.Millisecond {
		t.Fatalf("%+v", s)
	}
	if e := summarize(nil); e.presses != 0 || e.average != 0 || e.worst != 0 {
		t.Fatalf("%+v", e)
	}
	if said := s.String(); said != "average 20.0 ms, worst 30.0 ms" {
		t.Fatalf("%q", said)
	}
}

// TestKeysAlternateWithBackSpace checks a letter is followed by BackSpace.
func TestKeysAlternateWithBackSpace(t *testing.T) {
	if keyAt(0) != 'a' || keyAt(1) != backSpace || keyAt(2) != 'b' || keyAt(53) != backSpace || keyAt(52) != 'a' {
		t.Fatalf("%x %x %x", keyAt(0), keyAt(1), keyAt(2))
	}
}

func BenchmarkSummarize(b *testing.B) {
	took := []time.Duration{time.Millisecond, 2 * time.Millisecond, 3 * time.Millisecond}
	for b.Loop() {
		summarize(took)
	}
}
