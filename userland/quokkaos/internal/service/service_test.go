package service

import (
	"errors"
	"testing"
	"time"
)

func TestThePolicyDefault(t *testing.T) {
	f := &File{Name: "x", Command: []string{"/a"}}
	if f.Policy() != RestartOnFailure {
		t.Fatalf("default policy = %q", f.Policy())
	}
	f.Restart.Policy = RestartNo
	if f.Policy() != RestartNo {
		t.Fatalf("an explicit policy = %q", f.Policy())
	}
}

func TestParseBackoff(t *testing.T) {
	first, max, err := ParseBackoff("1s..30s")
	if err != nil || first != time.Second || max != 30*time.Second {
		t.Fatalf("ParseBackoff = %v %v %v", first, max, err)
	}
	for _, raw := range []string{"1s", "x..30s", "1s..y", "0s..1s", "1s..-1s", "30s..1s"} {
		var bad *BadValueError
		if _, _, err := ParseBackoff(raw); !errors.As(err, &bad) {
			t.Errorf("ParseBackoff(%q) = %v, want a BadValueError", raw, err)
		}
	}
}

func TestParseRate(t *testing.T) {
	count, window, err := ParseRate("5/60s")
	if err != nil || count != 5 || window != time.Minute {
		t.Fatalf("ParseRate = %v %v %v", count, window, err)
	}
	for _, raw := range []string{"5", "x/60s", "0/60s", "5/x", "5/0s"} {
		var bad *BadValueError
		if _, _, err := ParseRate(raw); !errors.As(err, &bad) {
			t.Errorf("ParseRate(%q) = %v, want a BadValueError", raw, err)
		}
	}
}

// Backoff doubles and then stops. The last case is the one that matters: a
// crash loop runs the attempt count up, and a delay computed by shifting
// would wrap to zero and spin.
func TestBackoffDoublesAndHoldsAtTheCeiling(t *testing.T) {
	first, max, err := ParseBackoff("1s..30s")
	if err != nil {
		t.Fatalf("ParseBackoff: %v", err)
	}
	for _, c := range []struct {
		attempt int
		want    time.Duration
	}{{1, time.Second}, {2, 2 * time.Second}, {3, 4 * time.Second},
		{4, 8 * time.Second}, {5, 16 * time.Second}, {6, 30 * time.Second},
		{70, 30 * time.Second}, {1 << 20, 30 * time.Second}} {
		if got := NextBackoff(first, max, c.attempt); got != c.want {
			t.Fatalf("attempt %d = %v, want %v", c.attempt, got, c.want)
		}
	}
}

func BenchmarkParseBackoff(b *testing.B) {
	for b.Loop() {
		_, _, _ = ParseBackoff("1s..30s")
	}
}

func BenchmarkParseRate(b *testing.B) {
	for b.Loop() {
		_, _, _ = ParseRate("5/60s")
	}
}

func BenchmarkNextBackoff(b *testing.B) {
	for b.Loop() {
		_ = NextBackoff(time.Second, 30*time.Second, 12)
	}
}
