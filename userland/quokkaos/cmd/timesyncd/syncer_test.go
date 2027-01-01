package main

import (
	"context"
	"errors"
	"io"
	"log"
	"os"
	"path/filepath"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/sntp"
)

type fakeClock struct {
	now time.Time
	set []time.Time
	err error
}

func (c *fakeClock) Now() time.Time { return c.now }
func (c *fakeClock) Set(t time.Time) error {
	c.set = append(c.set, t)
	return c.err
}

// fakeNet answers per server: a real-looking reply, or an error.
type fakeNet struct {
	answers map[string]time.Time
	asked   []string
}

func (f *fakeNet) Exchange(_ context.Context, server string, request func(time.Time) []byte) ([]byte, time.Time, time.Time, error) {
	f.asked = append(f.asked, server)
	at, ok := f.answers[server]
	if !ok {
		return nil, time.Time{}, time.Time{}, errors.New("no answer")
	}
	sent := time.Unix(100, 0)
	req := request(sent)
	reply := make([]byte, sntp.PacketSize)
	reply[0] = 4<<3 | 4
	reply[1] = 2
	copy(reply[24:32], req[40:48])
	copy(reply[32:40], stamp(at))
	copy(reply[40:48], stamp(at))
	return reply, sent, sent, nil
}

func stamp(t time.Time) []byte {
	r := sntp.Request(t) // a request carries its time at the transmit field
	return r[40:48]
}

func newSyncer(n Exchanger, c Clock, servers ...string) *syncer {
	return &syncer{net: n, clock: c, servers: servers, log: log.New(io.Discard, "", 0), ready: &countingMarker{}}
}

func TestOnceSetsTheClockFromTheFirstServerThatAnswers(t *testing.T) {
	now := time.Date(2026, 11, 3, 12, 0, 0, 0, time.UTC)
	n := &fakeNet{answers: map[string]time.Time{"b:123": now}}
	c := &fakeClock{now: time.Unix(100, 0)}
	if !newSyncer(n, c, "a:123", "b:123").once(context.Background()) {
		t.Fatal("not set")
	}
	if len(c.set) != 1 || c.set[0].Sub(now) > time.Microsecond || now.Sub(c.set[0]) > time.Microsecond {
		t.Fatalf("set %v", c.set)
	}
	if len(n.asked) != 2 {
		t.Fatalf("asked %v", n.asked)
	}
}

func TestOnceReportsFailure(t *testing.T) {
	c := &fakeClock{}
	if newSyncer(&fakeNet{}, c, "a:123").once(context.Background()) || len(c.set) != 0 {
		t.Fatal("set with no answer")
	}
	now := time.Date(2026, 11, 3, 12, 0, 0, 0, time.UTC)
	c = &fakeClock{err: errors.New("EPERM")}
	if newSyncer(&fakeNet{answers: map[string]time.Time{"a:123": now}}, c, "a:123").once(context.Background()) {
		t.Fatal("reported set when the kernel refused")
	}
}

func TestRunStopsWithItsContext(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	go func() {
		newSyncer(&fakeNet{}, &fakeClock{}, "a:123").run(ctx, time.Millisecond, time.Hour, time.Hour)
		close(done)
	}()
	time.Sleep(5 * time.Millisecond)
	cancel()
	select {
	case <-done:
	case <-time.After(time.Second):
		t.Fatal("run did not stop")
	}
}

// countingMarker counts MarkReady calls; the boot-wait timer calls it from
// its own goroutine, hence the lock.
type countingMarker struct {
	mu    sync.Mutex
	marks int
}

func (m *countingMarker) MarkReady() error {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.marks++
	return nil
}

func (m *countingMarker) count() int {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.marks
}

// runFor runs s until it has been running for d.
func runFor(s *syncer, d, bootWait time.Duration) {
	ctx, cancel := context.WithTimeout(context.Background(), d)
	defer cancel()
	s.run(ctx, time.Millisecond, time.Hour, bootWait)
}

func TestTheBootGateOpensOnTheFirstSync(t *testing.T) {
	now := time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC)
	s := newSyncer(&fakeNet{answers: map[string]time.Time{"a:123": now}}, &fakeClock{}, "a:123")
	runFor(s, 20*time.Millisecond, time.Hour)
	if got := s.ready.(*countingMarker).count(); got != 1 {
		t.Fatalf("marked ready %d times, want 1", got)
	}
}

func TestTheBootGateOpensAfterTheBootWaitWithNoAnswer(t *testing.T) {
	s := newSyncer(&fakeNet{}, &fakeClock{}, "a:123")
	runFor(s, 5*time.Millisecond, time.Hour)
	if s.ready.(*countingMarker).count() != 0 {
		t.Fatal("marked ready before the boot wait passed and with no answer")
	}
	runFor(s, 50*time.Millisecond, 10*time.Millisecond)
	if got := s.ready.(*countingMarker).count(); got != 1 {
		t.Fatalf("marked ready %d times after the boot wait, want 1", got)
	}
}

func TestTheBootGateOpensOnlyOnce(t *testing.T) {
	now := time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC)
	s := newSyncer(&fakeNet{answers: map[string]time.Time{"a:123": now}}, &fakeClock{}, "a:123")
	s.openGate(nil)
	s.openGate(errNoAnswerInTime)
	runFor(s, 20*time.Millisecond, time.Millisecond)
	if got := s.ready.(*countingMarker).count(); got != 1 {
		t.Fatalf("marked ready %d times, want 1", got)
	}
}

func TestFileMarkerCreatesTheFile(t *testing.T) {
	p := filepath.Join(t.TempDir(), "timesyncd.ready")
	if err := (fileMarker{path: p}).MarkReady(); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(p); err != nil {
		t.Fatalf("no ready file: %v", err)
	}
}

func TestFileMarkerWithNoPathDoesNothing(t *testing.T) {
	if err := (fileMarker{}).MarkReady(); err != nil {
		t.Fatal(err)
	}
}

func TestFileMarkerReportsAnUnwritablePath(t *testing.T) {
	if err := (fileMarker{path: filepath.Join(t.TempDir(), "missing", "x")}).MarkReady(); err == nil {
		t.Fatal("no error for a path whose directory does not exist")
	}
}

// fakeRestores counts up when told.
type fakeRestores struct{ n atomic.Uint64 }

func (f *fakeRestores) Count() uint64 { return f.n.Load() }

func TestTheClockIsSetAgainAfterAHibernation(t *testing.T) {
	net, clock, woke := &fakeNet{}, &fakeClock{}, &fakeRestores{}
	s := newSyncer(net, clock, "a:123")
	s.woke, s.look = woke, 5*time.Millisecond
	ctx, stop := context.WithCancel(context.Background())
	defer stop()
	done := make(chan bool, 1) // buffered for one answer: the test may end before it is read
	go func() { done <- s.sleep(ctx, time.Hour) }()
	time.Sleep(100 * time.Millisecond) // the wait has taken its first look by now
	woke.n.Add(1)
	select {
	case went := <-done:
		if !went {
			t.Fatal("the wait ended as if the service was stopping")
		}
	case <-time.After(5 * time.Second):
		t.Fatal("an hour's wait did not end when the machine came back from hibernation")
	}
}

func TestTheKernelsCountOfRestores(t *testing.T) {
	for text, want := range map[string]uint64{"result: 0\nstate: restored\nrestores: 3\n": 3, "result: 0\n": 0, "": 0, "restores: x\n": 0} {
		if got := restoresIn(text); got != want {
			t.Errorf("%q: %d, want %d", text, got, want)
		}
	}
}
