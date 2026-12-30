// SPDX-License-Identifier: MIT

package sysclock

import "time"

// Clock is the time, as the cores ask for it.
type Clock interface {
	Now() time.Time
}
