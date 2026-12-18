package webdav

import (
	"context"
	"errors"
	"log/slog"
	"net"
	"net/http"
	"sync"
	"time"
)

// server is one WebDAV listener's configuration and handler.
type server struct {
	cfg     Config
	handler http.Handler
	log     *slog.Logger
}

// New is a WebDAV server over deps with cfg (unset limits take defaults).
func New(cfg Config, deps Deps) Server {
	cfg = withDefaults(cfg)
	log := deps.Log
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	e := &env{
		cfg:   cfg,
		dir:   deps.Directory,
		auth:  deps.Auth,
		locks: newLockTable(cfg.MaxLocks, cfg.MaxLocksPerUser, time.Now),
		log:   log,
		start: time.Now(),
	}
	return &server{cfg: cfg, handler: newDispatcher(e), log: log}
}

// Serve answers requests on ln until ctx ends. Its one goroutine runs the
// http.Server; when ctx ends, Shutdown lets running requests finish for
// ShutdownTimeout and then closes every connection; the WaitGroup makes
// Serve return only after that goroutine has.
func (s *server) Serve(ctx context.Context, ln net.Listener) error {
	srv := s.httpServer(ctx)
	errc := make(chan error, 1) // 1: the goroutine's send must not block once Serve has returned
	var wg sync.WaitGroup
	wg.Add(1)
	go func() {
		defer wg.Done()
		errc <- srv.Serve(newLimitListener(ln, s.cfg.MaxConns, s.cfg.MaxConnsPerIP))
	}()
	select {
	case <-ctx.Done():
		s.shutdown(ctx, srv)
		wg.Wait()
		return nil
	case err := <-errc:
		wg.Wait()
		return err
	}
}

// httpServer is the http.Server with the configured bounds. Requests'
// contexts descend from ctx, so its end reaches every running handler.
func (s *server) httpServer(ctx context.Context) *http.Server {
	return &http.Server{
		Handler:           s.handler,
		ReadHeaderTimeout: s.cfg.ReadHeaderTimeout,
		IdleTimeout:       s.cfg.IdleTimeout,
		MaxHeaderBytes:    s.cfg.MaxHeaderBytes,
		ErrorLog:          slog.NewLogLogger(s.log.Handler(), slog.LevelDebug),
		BaseContext:       func(net.Listener) context.Context { return ctx },
	}
}

// shutdown stops srv gracefully within ShutdownTimeout, then forcibly.
// ctx has ended by then, so the deadline hangs off its uncancelled copy.
func (s *server) shutdown(ctx context.Context, srv *http.Server) {
	sctx, cancel := context.WithTimeout(context.WithoutCancel(ctx), s.cfg.ShutdownTimeout)
	defer cancel()
	if err := srv.Shutdown(sctx); err != nil && !errors.Is(err, context.DeadlineExceeded) {
		s.log.Debug("webdav shutdown", "err", err)
	}
	_ = srv.Close()
}
