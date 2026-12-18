package main

import "mattmierzwinski.com/rio/userland/quokkaos/internal/stats"

// Snapshotter is what the controller needs from the collector.
type Snapshotter interface {
	Take() stats.Snapshot
}
