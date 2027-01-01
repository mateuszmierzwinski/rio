package main

import (
	"context"
	"time"
)

// Exchanger sends one SNTP request and returns the reply and the client's
// clock readings around it.
type Exchanger interface {
	Exchange(ctx context.Context, server string, request func(sent time.Time) []byte) (reply []byte, sent, received time.Time, err error)
}

// Clock reads and sets the system's wall clock.
type Clock interface {
	Now() time.Time
	Set(t time.Time) error
}

// Restores counts how often the machine came back from hibernation. The
// clock stands still through one (the board has no clock chip), so the
// service sets it again at each.
type Restores interface {
	// Count gives the number so far; it only ever grows.
	Count() uint64
}

// Marker tells the supervisor the boot may continue: the clock is set, or
// waiting for it any longer would hold the boot for nothing.
type Marker interface {
	MarkReady() error
}
