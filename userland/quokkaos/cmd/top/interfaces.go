package main

import "mattmierzwinski.com/rio/userland/quokkaos/internal/stats"

// sampler takes one reading of the machine: stats.Collector over /proc.
type sampler interface {
	Take() stats.Snapshot
}

// files reads a whole file: /etc/passwd, for user names.
type files interface {
	ReadFile(path string) ([]byte, error)
}

// terminal is what top asks of the screen it draws on.
type terminal interface {
	// Keys delivers what is typed, a byte at a time; closed at end of input.
	Keys() <-chan byte
	// Rows is the window's height (24 when nothing knows better).
	Rows() int
	// Restore gives the terminal back as top found it.
	Restore()
}
