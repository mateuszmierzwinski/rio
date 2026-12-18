package supervisor

import (
	"context"
	"log/slog"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// supervisor is Supervisor over a fixed set of launchers.
//
// Goroutines: one per running server, started by start. It runs the
// server's Serve until the instance's context is cancelled (by Apply or
// Stop), records how it ended, and closes the instance's done channel; stop
// waits on that channel, so no server outlives Stop.
type supervisor struct {
	applyMu   sync.Mutex // serialises Apply and Stop (held while a server shuts down)
	mu        sync.Mutex // protects running and every instance's state and errText
	base      context.Context
	launchers map[shares.Protocol]Launcher
	running   map[shares.Protocol]*instance
	log       *slog.Logger
}

// New is the supervisor; base bounds every server's life.
func New(base context.Context, launchers map[shares.Protocol]Launcher, log *slog.Logger) Supervisor {
	return &supervisor{base: base, launchers: launchers, running: map[shares.Protocol]*instance{}, log: log}
}

// Apply keeps a server whose settings are unchanged and running, and
// otherwise stops it and (when enabled) starts it again with the new ones.
// A server that failed is retried on every Apply.
func (s *supervisor) Apply(settings map[shares.Protocol]config.ProtocolConfig) {
	s.applyMu.Lock()
	defer s.applyMu.Unlock()
	for p, l := range s.launchers {
		cfg := settings[p]
		if s.unchanged(p, cfg) {
			continue
		}
		s.stop(p)
		if cfg.Enabled {
			s.start(p, l, cfg)
		}
	}
}

// unchanged reports whether p runs with exactly cfg.
func (s *supervisor) unchanged(p shares.Protocol, cfg config.ProtocolConfig) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	cur := s.running[p]
	return cur != nil && cur.cfg == cfg && cur.state == StateRunning
}

// start opens and runs one server; the caller holds applyMu.
func (s *supervisor) start(p shares.Protocol, l Launcher, cfg config.ProtocolConfig) {
	inst := &instance{cfg: cfg, done: make(chan struct{}), state: StateRunning}
	runner, err := l.Open(cfg)
	if err != nil {
		inst.state, inst.errText = StateError, Sanitize(err)
		close(inst.done)
		s.log.Warn("protocol did not start", "protocol", string(p), "port", cfg.Port, "reason", inst.errText)
		s.set(p, inst)
		return
	}
	ctx, cancel := context.WithCancel(s.base)
	inst.cancel = cancel
	s.set(p, inst)
	s.log.Info("protocol started", "protocol", string(p), "port", cfg.Port)
	go s.serve(ctx, p, inst, runner)
}

// set records p's instance.
func (s *supervisor) set(p shares.Protocol, inst *instance) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.running[p] = inst
}

// serve runs one server and records how it ended. A server that returns
// while its context is still live stopped on its own: that is an error.
func (s *supervisor) serve(ctx context.Context, p shares.Protocol, inst *instance, r Runner) {
	defer close(inst.done)
	err := r.Serve(ctx)
	s.mu.Lock()
	defer s.mu.Unlock()
	if ctx.Err() == nil {
		inst.state, inst.errText = StateError, textStopped
		s.log.Warn("protocol stopped unexpectedly", "protocol", string(p), "reason", Sanitize(err))
		return
	}
	inst.state = StateStopped
}

// stop ends one server and waits for it; the caller holds applyMu.
func (s *supervisor) stop(p shares.Protocol) {
	inst := s.take(p)
	if inst == nil {
		return
	}
	if inst.cancel != nil {
		inst.cancel()
	}
	<-inst.done
	s.log.Info("protocol stopped", "protocol", string(p))
}

// take removes and returns p's instance.
func (s *supervisor) take(p shares.Protocol) *instance {
	s.mu.Lock()
	defer s.mu.Unlock()
	inst := s.running[p]
	delete(s.running, p)
	return inst
}

func (s *supervisor) Status() map[shares.Protocol]Status {
	s.mu.Lock()
	defer s.mu.Unlock()
	out := make(map[shares.Protocol]Status, len(s.launchers))
	for p := range s.launchers {
		st := Status{State: StateStopped}
		if inst := s.running[p]; inst != nil {
			st = Status{State: inst.state, Error: inst.errText, Port: inst.cfg.Port}
		}
		out[p] = st
	}
	return out
}

func (s *supervisor) Stop() {
	s.applyMu.Lock()
	defer s.applyMu.Unlock()
	for p := range s.launchers {
		s.stop(p)
	}
}
