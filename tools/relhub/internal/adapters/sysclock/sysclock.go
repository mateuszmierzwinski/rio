// SPDX-License-Identifier: MIT

// Package sysclock is the machine's clock.
package sysclock

import "time"

// system reads the machine's clock.
type system struct{}

// New is the machine's clock.
func New() Clock { return system{} }

// Now implements Clock.
func (system) Now() time.Time { return time.Now() }
