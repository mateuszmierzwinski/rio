package ftp

import (
	"context"
	"errors"
	"log/slog"
	"net"
	"sync"
	"time"
)

// rejectWriteTimeout bounds the one line written to a connection turned
// away for being over a cap.
const rejectWriteTimeout = 200 * time.Millisecond

// server is the FTP service: its settings, wiring and command table. One
// server may Serve several listeners; each Serve call has its own caps.
type server struct {
	cfg      Config
	deps     Deps
	log      *slog.Logger
	publicIP net.IP
	commands map[string]commandHandler
	preAuth  map[string]bool
}

// New is an FTP service with cfg's limits (zero fields defaulted) over deps.
// A nil Log discards.
func New(cfg Config, deps Deps) Server {
	log := deps.Log
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	cfg = withDefaults(cfg)
	pub := publicIPv4(cfg.PublicHost)
	if cfg.PublicHost != "" && pub == nil {
		log.Warn("ftp: PublicHost is not an IPv4 address; advertising the local address")
	}
	return &server{
		cfg: cfg, deps: deps, log: log, publicIP: pub,
		commands: newCommandTable(cfg.AllowActive),
		preAuth:  newPreAuthSet(),
	}
}

// Serve answers connections from ln until ctx ends. Every session runs in a
// goroutine owned by this call and tracked by wg: it ends when its client
// leaves or ctx ends (the AfterFunc in the session closes its connection),
// and Serve waits for all of them after closing ln. The defers run cancel
// before wg.Wait, so a listener error also stops every session.
func (s *server) Serve(ctx context.Context, ln net.Listener) error {
	var wg sync.WaitGroup
	defer wg.Wait()
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	context.AfterFunc(ctx, func() { _ = ln.Close() })
	lim := newConnLimiter(s.cfg.MaxConns, s.cfg.MaxConnsPerIP)
	return s.acceptLoop(ctx, ln, lim, &wg)
}

// acceptLoop accepts until ctx ends (nil) or the listener fails for good. A
// transient failure (out of descriptors) backs off instead of spinning.
func (s *server) acceptLoop(ctx context.Context, ln net.Listener, lim *connLimiter, wg *sync.WaitGroup) error {
	var backoff time.Duration
	for {
		c, err := ln.Accept()
		if ctx.Err() != nil {
			closeIfAny(c)
			return nil
		}
		if errors.Is(err, net.ErrClosed) {
			return err
		}
		if err != nil {
			backoff = nextBackoff(backoff)
			s.log.Warn("ftp: accept failed; backing off", "delay", backoff)
			sleepCtx(ctx, backoff)
			continue
		}
		backoff = 0
		s.admit(ctx, c, lim, wg)
	}
}

// admit starts a session for c, or turns it away with 421 when a cap is
// reached. The session goroutine is owned by Serve's wg; it releases its
// slot in the limiter when it ends.
func (s *server) admit(ctx context.Context, c net.Conn, lim *connLimiter, wg *sync.WaitGroup) {
	ip := remoteIP(c.RemoteAddr())
	key := ipKey(ip)
	if !lim.acquire(key) {
		s.log.Warn("ftp: connection refused: cap reached", "from", key)
		rejectBusy(c)
		return
	}
	wg.Add(1)
	go func() {
		defer wg.Done()
		defer lim.release(key)
		newSession(ctx, s.sessionEnv(), c, ip).run()
	}()
}

// sessionEnv is what a session needs from the service, and nothing else.
func (s *server) sessionEnv() sessionEnv {
	return sessionEnv{
		cfg: s.cfg, dir: s.deps.Directory, auth: s.deps.Auth, log: s.log,
		publicIP: s.publicIP, commands: s.commands, preAuth: s.preAuth,
	}
}

// rejectBusy answers 421 and closes a connection over a cap.
func rejectBusy(c net.Conn) {
	defer func() { _ = c.Close() }()
	_ = c.SetWriteDeadline(time.Now().Add(rejectWriteTimeout))
	_, _ = c.Write([]byte(formatReply(421, msgTooMany)))
}

// closeIfAny closes a connection accepted just as the service stopped.
func closeIfAny(c net.Conn) {
	if c != nil {
		_ = c.Close()
	}
}
