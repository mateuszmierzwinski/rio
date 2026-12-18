package service

import (
	"strconv"
	"strings"
	"time"
)

// The option names a BadValueError reports.
const (
	keyBackoff     = "restart.backoff"
	keyMaxInWindow = "restart.max_in_window"
)

// ParseBackoff reads "1s..30s" as a first delay and a ceiling.
//
// Two values rather than one because a fixed delay is wrong at both ends: a
// second is too long to wait for a service that died on a transient bind,
// and too short to keep trying a service whose dependency is gone. The range
// is what lets the delay grow.
func ParseBackoff(raw string) (first, max time.Duration, err error) {
	lo, hi, found := strings.Cut(raw, "..")
	if !found {
		return 0, 0, &BadValueError{Key: keyBackoff, Value: raw, Why: "not of the form 1s..30s"}
	}
	if first, err = time.ParseDuration(lo); err != nil || first <= 0 {
		return 0, 0, &BadValueError{Key: keyBackoff, Value: raw, Why: "first delay is not a positive duration"}
	}
	if max, err = time.ParseDuration(hi); err != nil || max <= 0 {
		return 0, 0, &BadValueError{Key: keyBackoff, Value: raw, Why: "ceiling is not a positive duration"}
	}
	if max < first {
		return 0, 0, &BadValueError{Key: keyBackoff, Value: raw, Why: "ceiling is below the first delay"}
	}
	return first, max, nil
}

// ParseRate reads "5/60s" as a count and a window.
//
// It is the crash-loop limit: more than count starts inside window means the
// service is not going to come up, and retrying for ever burns the board's
// only processor on something that cannot work.
func ParseRate(raw string) (count int, window time.Duration, err error) {
	n, w, found := strings.Cut(raw, "/")
	if !found {
		return 0, 0, &BadValueError{Key: keyMaxInWindow, Value: raw, Why: "not of the form 5/60s"}
	}
	if count, err = strconv.Atoi(n); err != nil || count <= 0 {
		return 0, 0, &BadValueError{Key: keyMaxInWindow, Value: raw, Why: "count is not a positive integer"}
	}
	if window, err = time.ParseDuration(w); err != nil || window <= 0 {
		return 0, 0, &BadValueError{Key: keyMaxInWindow, Value: raw, Why: "window is not a positive duration"}
	}
	return count, window, nil
}

// NextBackoff is the delay before attempt n, counting the first restart as 1.
//
// Doubling from the first delay and stopping at the ceiling. Written as a
// loop rather than a shift so that a large attempt count cannot overflow into
// a small delay — a crash loop is exactly where that would happen, and a
// backoff that wraps to zero is a busy loop.
func NextBackoff(first, max time.Duration, attempt int) time.Duration {
	if attempt <= 1 {
		return first
	}
	delay := first
	for i := 1; i < attempt; i++ {
		delay *= 2
		if delay >= max {
			return max
		}
	}
	return delay
}
