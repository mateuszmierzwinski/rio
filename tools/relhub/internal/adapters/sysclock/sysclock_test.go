// SPDX-License-Identifier: MIT

package sysclock

import (
	"testing"
	"time"
)

func TestNowIsNow(t *testing.T) {
	if since := time.Since(New().Now()); since < 0 || since > time.Minute {
		t.Fatalf("the clock is %v away from the clock", since)
	}
}
