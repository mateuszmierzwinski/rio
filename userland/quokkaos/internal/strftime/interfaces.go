package strftime

import "time"

// conversion renders one %… of a format, its flags and width applied.
type conversion interface {
	render(t time.Time, sp spec) string
}
