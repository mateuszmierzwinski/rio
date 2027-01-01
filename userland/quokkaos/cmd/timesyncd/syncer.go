package main

import (
	"context"
	"log"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/sntp"
)

// syncer keeps the wall clock set from a time server: the board has no
// real-time clock, so without it QuokkaOS believes it is 1970 — file dates
// are wrong and an S3 server refuses every signed request as skewed.
type syncer struct {
	net     Exchanger
	clock   Clock
	servers []string
	log     *log.Logger
	ready   Marker
	woke    Restores      // nil: nobody to ask
	look    time.Duration // how often a wait looks at woke; 0: lookEvery
	gate    sync.Once     // the boot gate opens once, from run or from the boot-wait timer
}

// once asks each server in turn until one answers believably, then sets
// the clock. It reports whether the clock was set.
func (s *syncer) once(ctx context.Context) bool {
	for _, server := range s.servers {
		reply, sent, received, err := s.net.Exchange(ctx, server, sntp.Request)
		if err == nil {
			var a sntp.Answer
			if a, err = sntp.Parse(reply, sent, received); err == nil {
				return s.set(server, a)
			}
		}
		s.log.Printf("timesyncd: %s: %v", server, err)
	}
	return false
}

// set moves the clock to the answer and says how far it moved.
func (s *syncer) set(server string, a sntp.Answer) bool {
	before := s.clock.Now()
	if err := s.clock.Set(a.Now); err != nil {
		s.log.Printf("timesyncd: cannot set the clock: %v", err)
		return false
	}
	s.log.Printf("timesyncd: %s (stratum %d, round trip %v): clock moved %v", server, a.Stratum,
		a.RoundTrip.Round(time.Millisecond), a.Now.Sub(before).Round(time.Millisecond))
	return true
}

// run syncs at once, retries every `retry` until it succeeds, then resyncs
// every `every`, until ctx ends. The boot gate opens on the first sync, or
// after bootWait with none: services ordered after the clock then start
// anyway, because a board with no network must still boot.
//
// The bootWait timer's goroutine belongs to time.AfterFunc; it only opens
// the gate, which sync.Once makes safe against run opening it too, and the
// deferred Stop retires it when run returns.
func (s *syncer) run(ctx context.Context, retry, every, bootWait time.Duration) {
	timer := time.AfterFunc(bootWait, func() { s.openGate(errNoAnswerInTime) })
	defer timer.Stop()
	for {
		wait := retry
		if s.once(ctx) {
			s.openGate(nil)
			wait = every
		}
		if !s.sleep(ctx, wait) {
			return
		}
	}
}

// lookEvery is how often a wait looks whether the machine hibernated meanwhile.
const lookEvery = 5 * time.Second

// restoresNow gives the count of restores, 0 with nobody to ask.
func (s *syncer) restoresNow() uint64 {
	if s.woke == nil {
		return 0
	}
	return s.woke.Count()
}

// sleep waits `wait`, or less when the machine comes back from hibernation
// meanwhile: its clock is then behind by as long as it was off. False when
// ctx ended.
func (s *syncer) sleep(ctx context.Context, wait time.Duration) bool {
	seen, step := s.restoresNow(), s.look
	if step <= 0 {
		step = lookEvery
	}
	for left := wait; left > 0; left -= step {
		select {
		case <-ctx.Done():
			return false
		case <-time.After(min(left, step)):
		}
		if s.restoresNow() != seen {
			s.log.Printf("timesyncd: back from hibernation: setting the clock again")
			return true
		}
	}
	return true
}

// openGate marks the service ready, once. why is nil when the clock was
// set, or the reason services are being let through with it unset.
func (s *syncer) openGate(why error) {
	s.gate.Do(func() {
		if why != nil {
			s.log.Printf("timesyncd: %v; letting the boot continue, still trying", why)
		}
		if err := s.ready.MarkReady(); err != nil {
			s.log.Printf("timesyncd: cannot mark the service ready: %v", err)
		}
	})
}
