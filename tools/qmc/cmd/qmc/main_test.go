package main

import (
	"errors"
	"os"
	"path/filepath"
	"testing"
	"time"
)

// The composition root's own logic: the flag validation, the clock, and
// the wiring. Everything else here is adapters, tested where they live.

// set puts flag values in place for one test and puts them back after.
func set(t *testing.T, address string, every, wait, first, longest time.Duration) {
	t.Helper()
	old := [...]any{*addr, *interval, *timeout, *retry, *backoff}
	*addr, *interval, *timeout, *retry, *backoff = address, every, wait, first, longest
	t.Cleanup(func() {
		*addr = old[0].(string)
		*interval, *timeout = old[1].(time.Duration), old[2].(time.Duration)
		*retry, *backoff = old[3].(time.Duration), old[4].(time.Duration)
	})
}

func TestValidateAcceptsSensibleFlags(t *testing.T) {
	set(t, "192.168.86.247:9910", 2*time.Second, time.Second, time.Second, 15*time.Second)
	if err := validate(); err != nil {
		t.Fatalf("validate: %v", err)
	}
}

func TestValidateRefusals(t *testing.T) {
	cases := []struct {
		name                        string
		address                     string
		every, wait, first, longest time.Duration
		want                        error
	}{
		{"no address", "", time.Second, time.Second, time.Second, time.Second, errNoAddress},
		{"no interval", "b:1", 0, time.Second, time.Second, time.Second, errNonPositive},
		{"a negative interval", "b:1", -time.Second, time.Second, time.Second, time.Second, errNonPositive},
		{"no timeout", "b:1", time.Second, 0, time.Second, time.Second, errNonPositive},
		{"no retry", "b:1", time.Second, time.Second, 0, time.Second, errNonPositive},
		{"a cap below the first wait", "b:1", time.Second, time.Second, 10 * time.Second, time.Second, errBackoffTooShort},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			set(t, c.address, c.every, c.wait, c.first, c.longest)
			if err := validate(); !errors.Is(err, c.want) {
				t.Fatalf("validate() = %v, want %v", err, c.want)
			}
		})
	}
}

// A zero interval is refused rather than clamped: reading a four-core
// board with a from-scratch kernel as fast as the network allows is a
// denial of service aimed at the thing being measured.
func TestAZeroIntervalIsRefusedRatherThanCorrected(t *testing.T) {
	set(t, "b:1", 0, time.Second, time.Second, time.Second)
	if err := validate(); err == nil {
		t.Fatal("a zero interval was accepted")
	}
	if *interval != 0 {
		t.Fatalf("validate changed the flag to %v instead of refusing it", *interval)
	}
}

func TestDepsWiresEveryPort(t *testing.T) {
	set(t, "10.0.0.5:9910", 3*time.Second, time.Second, time.Second, 9*time.Second)
	d := deps(nil)
	switch {
	case d.Dial == nil || d.Dial("10.0.0.5:9910") == nil:
		t.Fatal("Dial is not wired")
	case d.Clock == nil || d.Clock.Now().IsZero():
		t.Fatal("the clock is not wired")
	case d.Address != "10.0.0.5:9910" || d.Interval != 3*time.Second:
		t.Fatalf("deps = %+v", d)
	case d.Retry.First != time.Second || d.Retry.Max != 9*time.Second:
		t.Fatalf("the retry policy is %+v", d.Retry)
	case d.Brand != brand || d.Version == "":
		t.Fatalf("the brand is %q and the version %q", d.Brand, d.Version)
	}
	// Spawn is left nil on purpose: the binary gets a goroutine per
	// attempt, and only a test replaces that.
	if d.Spawn != nil {
		t.Fatal("the binary wired a Spawn of its own")
	}
}

func TestWallClockMoves(t *testing.T) {
	clock := wallClock{}
	first := clock.Now()
	if clock.Now().Before(first) {
		t.Fatal("the clock went backwards")
	}
}

func TestDiagnosticsWritesWhereItIsTold(t *testing.T) {
	path := filepath.Join(t.TempDir(), "qmc.log")
	closeLog, err := diagnostics(path)
	if err != nil {
		t.Fatalf("diagnostics: %v", err)
	}
	closeLog()
	info, err := os.Stat(path)
	if err != nil {
		t.Fatalf("stat: %v", err)
	}
	// The log can hold a board's own words, so it is the operator's alone.
	if mode := info.Mode().Perm(); mode != 0o600 {
		t.Fatalf("the log is mode %o", mode)
	}
}

// With no path the log goes nowhere, which is what keeps a library's line
// from being drawn over the window.
func TestDiagnosticsWithNoPathDiscards(t *testing.T) {
	closeLog, err := diagnostics("")
	if err != nil {
		t.Fatalf("diagnostics: %v", err)
	}
	closeLog()
}

func TestDiagnosticsReportsAPathItCannotWrite(t *testing.T) {
	if _, err := diagnostics(filepath.Join(t.TempDir(), "no-such-directory", "qmc.log")); err == nil {
		t.Fatal("an unwritable log path was accepted")
	}
}

func BenchmarkValidate(b *testing.B) {
	*addr, *interval, *timeout = "b:1", time.Second, time.Second
	*retry, *backoff = time.Second, time.Second
	for b.Loop() {
		_ = validate()
	}
}
