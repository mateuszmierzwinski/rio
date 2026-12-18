package procsource

import "errors"

// The reasons a /proc reader has no value. Each one becomes the note the
// console shows under a metric, so they are written to be read by whoever
// is looking at the board rather than by a program.
var (
	// ErrUnreadable is the sensor itself saying its reading cannot be
	// believed — the board's kernel writes "unreadable" where the number
	// goes. Reporting that as 0 °C would be a lie about a working sensor.
	ErrUnreadable = errors.New("the sensor reports its reading is unreadable")
	// ErrNoField is a file that exists and does not carry the field this
	// source needs. It is distinct from a missing file: one means the
	// kernel has no such source, the other that it has a different one.
	ErrNoField = errors.New("the file does not carry this field")
	// ErrNotANumber is a field whose value is not one.
	ErrNotANumber = errors.New("the field's value is not a number")
	// ErrBaseline is the first CPU reading. A busy percentage is the
	// difference between two readings, so the first one has no answer and
	// says so rather than reporting an idle machine.
	ErrBaseline = errors.New("the first reading is a baseline; a busy percentage needs two")
	// ErrNoProgress is two CPU readings that did not advance — the same
	// tick twice, or counters that went backwards. There is no percentage
	// to report for no elapsed time, and zero would read as an idle
	// machine.
	ErrNoProgress = errors.New("the two readings did not advance; no time passed between them")
	// ErrNoCPULine is a /proc/stat with no usable aggregate "cpu" line:
	// none at all, or one too short to say what was idle.
	ErrNoCPULine = errors.New("the file has no usable aggregate cpu line")
)
