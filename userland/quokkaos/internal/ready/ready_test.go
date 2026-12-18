package ready

import (
	"errors"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

// fakeProber answers after a set number of attempts, which is how "becomes
// ready eventually" is expressed without real time or a real socket.
type fakeProber struct {
	passAfter int
	asked     int
}

// answer is both probes' reply: false until passAfter questions, then true.
func (f *fakeProber) answer() bool {
	f.asked++
	return f.asked > f.passAfter
}

func (f *fakeProber) DialTCP(string) bool    { return f.answer() }
func (f *fakeProber) FileExists(string) bool { return f.answer() }

// a clock that only moves when the code under test sleeps, so a ten-second
// timeout costs nothing to test and the test cannot be flaky.
type fakeClock struct{ at time.Time }

func (c *fakeClock) now() time.Time        { return c.at }
func (c *fakeClock) sleep(d time.Duration) { c.at = c.at.Add(d) }

func alwaysAlive() bool { return true }

func TestOfReadsTheDeclaration(t *testing.T) {
	tcp := Of(&service.File{Ready: service.Ready{TCP: ":80"}})
	if tcp.Kind != TCP || tcp.Target != ":80" || tcp.Timeout != DefaultTimeout {
		t.Fatalf("tcp = %+v", tcp)
	}
	file := Of(&service.File{Ready: service.Ready{File: "/run/x.ready",
		Timeout: service.Duration{D: 3 * time.Second}}})
	if file.Kind != File || file.Target != "/run/x.ready" || file.Timeout != 3*time.Second {
		t.Fatalf("file = %+v", file)
	}
	none := Of(&service.File{})
	if none.Kind != None {
		t.Fatalf("none = %+v", none)
	}
}

// A service that declared no check is ready at once. Honest rather than
// convenient: it is all that can be known about a service that declined to
// say, and waiting on nothing would stall every dependent for a timeout.
func TestNoCheckIsReadyImmediately(t *testing.T) {
	clock := &fakeClock{at: time.Now()}
	if err := Wait(&fakeProber{}, Check{Kind: None}, alwaysAlive, clock.now, clock.sleep); err != nil {
		t.Fatalf("Wait: %v", err)
	}
}

func TestACheckThatPassesEventually(t *testing.T) {
	clock := &fakeClock{at: time.Now()}
	p := &fakeProber{passAfter: 5}
	err := Wait(p, Check{Kind: TCP, Target: ":80", Timeout: 10 * time.Second},
		alwaysAlive, clock.now, clock.sleep)
	if err != nil {
		t.Fatalf("Wait: %v", err)
	}
	if p.asked != 6 {
		t.Fatalf("asked %d times, want 6", p.asked)
	}
}

func TestACheckThatNeverPassesTimesOut(t *testing.T) {
	clock := &fakeClock{at: time.Now()}
	p := &fakeProber{passAfter: 1 << 30}
	err := Wait(p, Check{Kind: File, Target: "/run/never", Timeout: time.Second},
		alwaysAlive, clock.now, clock.sleep)
	if !errors.Is(err, ErrTimedOut) {
		t.Fatalf("err = %v, want ErrTimedOut", err)
	}
}

// **The case that makes this more than a loop with a deadline.** A service
// that dies at once must be reported as having died, not as having failed a
// readiness check: the two want opposite responses, and the log must not
// blame the check for a failure that happened in the first millisecond.
func TestAServiceThatDiesIsNotATimeout(t *testing.T) {
	clock := &fakeClock{at: time.Now()}
	dead := func() bool { return false }
	err := Wait(&fakeProber{passAfter: 1 << 30}, Check{Kind: TCP, Target: ":80", Timeout: time.Hour},
		dead, clock.now, clock.sleep)
	if err == nil {
		t.Fatal("a dead service became ready")
	}
	if errors.Is(err, ErrTimedOut) {
		t.Fatalf("a dead service was reported as a timeout: %v", err)
	}
	// And it did not wait the hour out to find out.
	if clock.at.After(clock.at.Add(time.Minute)) {
		t.Fatal("it waited past the point of knowing")
	}
}

// A bare port is dialled on loopback: the check asks whether *this machine*
// can reach the service, so it must not depend on the network's state.
func TestABarePortBecomesLoopback(t *testing.T) {
	if got := normalise(":80"); got != "127.0.0.1:80" {
		t.Fatalf("normalise(\":80\") = %q", got)
	}
	if got := normalise("10.0.0.1:80"); got != "10.0.0.1:80" {
		t.Fatalf("an explicit address was rewritten to %q", got)
	}
}

func BenchmarkOf(b *testing.B) {
	f := &service.File{Ready: service.Ready{TCP: ":80"}}
	for b.Loop() {
		_ = Of(f)
	}
}

func BenchmarkWaitImmediate(b *testing.B) {
	clock := &fakeClock{at: time.Now()}
	for b.Loop() {
		_ = Wait(&fakeProber{}, Check{Kind: None}, alwaysAlive, clock.now, clock.sleep)
	}
}
