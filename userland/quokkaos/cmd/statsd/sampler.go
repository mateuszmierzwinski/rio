package main

import (
	"context"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// sampler takes a snapshot on a fixed beat and hands out the latest one.
//
// **Requests no longer drive the collector.** Each GET /api/stats read
// every /proc file — a process directory each — so a client polling fast
// cost the board real CPU, and two pollers halved each other's CPU
// percentages (the busy share is "since the last call"). One beat gives one
// definition of the share and a fixed cost however many clients look.
type sampler struct {
	src  Snapshotter
	mu   sync.RWMutex // protects last
	last stats.Snapshot
}

func newSampler(src Snapshotter) *sampler {
	s := &sampler{src: src}
	s.last = src.Take()
	return s
}

// Take is the latest snapshot.
func (s *sampler) Take() stats.Snapshot {
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.last
}

// run samples every interval until ctx ends. The caller owns the
// goroutine running it; it returns when ctx is cancelled.
func (s *sampler) run(ctx context.Context, interval time.Duration) {
	t := time.NewTicker(interval)
	defer t.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-t.C:
			snap := s.src.Take()
			s.mu.Lock()
			s.last = snap
			s.mu.Unlock()
		}
	}
}
