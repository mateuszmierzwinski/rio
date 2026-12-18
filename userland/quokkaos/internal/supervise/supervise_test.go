package supervise

import (
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/service"
)

var t0 = time.Date(2026, 10, 25, 12, 0, 0, 0, time.UTC)

func policy(kind service.RestartPolicy) Policy {
	return Policy{Kind: kind, First: time.Second, Max: 30 * time.Second,
		MaxStarts: 5, Window: 60 * time.Second}
}

// The three policies, against the three kinds of exit. This is the table the
// whole package exists to implement, so it is tested as a table.
func TestEachPolicyAgainstEachKindOfExit(t *testing.T) {
	clean := Exit{Code: 0, At: t0}
	failed := Exit{Code: 1, At: t0}
	killed := Exit{Code: 0, Signalled: true, At: t0}
	for _, c := range []struct {
		kind service.RestartPolicy
		exit Exit
		want Decision
		why  string
	}{
		{service.RestartNo, clean, Leave, "no never restarts"},
		{service.RestartNo, failed, Leave, "not even on failure"},
		{service.RestartOnFailure, clean, Leave, "a clean exit is not a failure"},
		{service.RestartOnFailure, failed, Restart, "a non-zero exit is"},
		{service.RestartOnFailure, killed, Leave, "a service we killed did what it was told"},
		{service.RestartAlways, clean, Restart, "always means always"},
		{service.RestartAlways, failed, Restart, "always means always"},
		{service.RestartAlways, killed, Restart, "always means always"},
	} {
		got, _, _ := Judge(policy(c.kind), History{}, c.exit)
		if got != c.want {
			t.Fatalf("%s/%v = %v, want %v (%s)", c.kind, c.exit, got, c.want, c.why)
		}
	}
}

// The delay grows with consecutive restarts and stops at the ceiling.
func TestTheDelayGrowsPerRestart(t *testing.T) {
	p := policy(service.RestartAlways)
	p.MaxStarts = 100 // out of the way: this test is about the delay
	h := History{}
	want := []time.Duration{time.Second, 2 * time.Second, 4 * time.Second, 8 * time.Second,
		16 * time.Second, 30 * time.Second, 30 * time.Second}
	for i, expect := range want {
		var decision Decision
		var delay time.Duration
		decision, delay, h = Judge(p, h, Exit{Code: 1, At: t0.Add(time.Duration(i) * time.Second)})
		if decision != Restart {
			t.Fatalf("restart %d was %v", i+1, decision)
		}
		if delay != expect {
			t.Fatalf("restart %d delayed %v, want %v", i+1, delay, expect)
		}
	}
}

// Past the rate, the service is given up on. The boundary is the point: five
// in a window is allowed, the sixth is not.
func TestTheCrashLoopLimitIsTheSixthStartNotTheFifth(t *testing.T) {
	p := policy(service.RestartAlways)
	h := History{}
	for i := 1; i <= 5; i++ {
		var d Decision
		d, _, h = Judge(p, h, Exit{Code: 1, At: t0.Add(time.Duration(i) * time.Second)})
		if d != Restart {
			t.Fatalf("start %d was %v, want a restart", i, d)
		}
	}
	d, _, _ := Judge(p, h, Exit{Code: 1, At: t0.Add(6 * time.Second)})
	if d != GiveUp {
		t.Fatalf("the sixth start was %v, want GiveUp", d)
	}
}

// Starts that have left the window do not count, which is what makes the
// limit a *rate* rather than a lifetime total. A service that fails once an
// hour must never be given up on.
func TestStartsOutsideTheWindowAreForgotten(t *testing.T) {
	p := policy(service.RestartAlways)
	h := History{}
	for i := 1; i <= 20; i++ {
		var d Decision
		at := t0.Add(time.Duration(i) * time.Hour)
		d, _, h = Judge(p, h, Exit{Code: 1, At: at})
		if d != Restart {
			t.Fatalf("hourly failure %d was %v, want a restart", i, d)
		}
	}
	// And the slice stayed bounded, which matters in a process that must
	// never exit: twenty failures must not be twenty remembered starts.
	if len(h.Starts) > p.MaxStarts+1 {
		t.Fatalf("history holds %d starts after 20 hourly failures", len(h.Starts))
	}
}

// Becoming ready clears the consecutive count, so a long-lived service is
// not punished for a restart it recovered from months ago.
func TestBecomingReadyResetsTheBackoff(t *testing.T) {
	p := policy(service.RestartAlways)
	p.MaxStarts = 100
	h := History{}
	for i := 0; i < 4; i++ {
		_, _, h = Judge(p, h, Exit{Code: 1, At: t0.Add(time.Duration(i) * time.Second)})
	}
	h = h.BecameReady()
	_, delay, _ := Judge(p, h, Exit{Code: 1, At: t0.Add(time.Hour)})
	if delay != time.Second {
		t.Fatalf("after becoming ready the next delay was %v, want the first delay", delay)
	}
}

// Judging does not mutate the caller's history, so the same situation can be
// judged twice and a caller can decide before it records.
func TestJudgeDoesNotMutateItsArgument(t *testing.T) {
	p := policy(service.RestartAlways)
	h := History{Starts: []time.Time{t0}, Attempt: 1}
	_, first, _ := Judge(p, h, Exit{Code: 1, At: t0.Add(time.Second)})
	_, second, _ := Judge(p, h, Exit{Code: 1, At: t0.Add(time.Second)})
	if first != second {
		t.Fatalf("the same judgement twice gave %v then %v", first, second)
	}
	if len(h.Starts) != 1 || h.Attempt != 1 {
		t.Fatalf("the caller's history changed: %+v", h)
	}
}

// An exit is successful only when it is both zero and unsignalled: a service
// killed by a signal has not completed, whatever its code happens to be.
func TestASignalledZeroIsNotSuccess(t *testing.T) {
	if (Exit{Code: 0, Signalled: true}).Ok() {
		t.Fatal("a signalled exit with code 0 reported success")
	}
	if !(Exit{Code: 0}).Ok() {
		t.Fatal("a clean exit reported failure")
	}
}

// The defaults are applied where a file says nothing, and a file that says
// something is believed.
func TestPolicyOfAppliesDefaultsAndOverrides(t *testing.T) {
	bare := PolicyOf(&service.File{})
	if bare.Kind != service.RestartOnFailure || bare.First != time.Second ||
		bare.Max != 30*time.Second || bare.MaxStarts != 5 || bare.StopTimeout != 10*time.Second {
		t.Fatalf("defaults = %+v", bare)
	}
	set := PolicyOf(&service.File{
		Restart: service.Restart{Policy: service.RestartAlways, Backoff: "2s..4s", MaxInWindow: "9/30s"},
		Stop:    service.Stop{Timeout: service.Duration{D: 3 * time.Second}},
	})
	if set.Kind != service.RestartAlways || set.First != 2*time.Second || set.Max != 4*time.Second ||
		set.MaxStarts != 9 || set.Window != 30*time.Second || set.StopTimeout != 3*time.Second {
		t.Fatalf("overrides = %+v", set)
	}
}

func BenchmarkJudge(b *testing.B) {
	p := policy(service.RestartAlways)
	h := History{}
	for b.Loop() {
		_, _, _ = Judge(p, h, Exit{Code: 1, At: t0})
	}
}

func BenchmarkPolicyOf(b *testing.B) {
	f := &service.File{Restart: service.Restart{Backoff: "1s..30s", MaxInWindow: "5/60s"}}
	for b.Loop() {
		_ = PolicyOf(f)
	}
}
