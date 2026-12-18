package main

import "time"

// options are the command line's choices.
type options struct {
	delay      time.Duration // between screens
	iterations int           // screens to draw; 0 = until q
	batch      bool          // plain screens one after another, no clearing
}

// row is one process as top shows it.
type row struct {
	pid, ppid int
	user      string
	cpuPct    float64 // user-mode share of one hart since the last screen
	resBytes  uint64
	cpuNs     uint64 // user-mode time since it started
	name      string
}

// screen is everything one refresh draws.
type screen struct {
	header []string
	rows   []row
}
