// Package sysclock is the regress.Clock port over the real clock.
package sysclock

import (
	"context"
	"time"

	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

// clock is the system clock.
type clock struct{}

// New returns the system Clock.
func New() regress.Clock { return clock{} }

// Now is time.Now.
func (clock) Now() time.Time { return time.Now() }

// Sleep waits d, or less when ctx ends first (then it returns ctx's error).
func (clock) Sleep(ctx context.Context, d time.Duration) error {
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-t.C:
		return nil
	case <-ctx.Done():
		return ctx.Err()
	}
}
