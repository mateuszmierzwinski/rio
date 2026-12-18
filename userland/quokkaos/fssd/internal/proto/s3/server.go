package s3

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"io"
	"log/slog"
	"net"
	"net/http"
	"strings"
	"time"
)

// The defaults Config.withDefaults fills in.
const (
	defaultRegion            = "us-east-1"
	defaultMaxObjectSize     = 5 << 30 // 5 GiB: S3's single PUT limit
	defaultMaxPartSize       = 5 << 30
	defaultMinPartSize       = 5 << 20 // 5 MiB: S3's smallest part but the last
	defaultMaxXMLBytes       = 1 << 20
	defaultMaxHeaderBytes    = 64 << 10
	defaultMaxConcurrent     = 64
	defaultMaxConns          = 256
	defaultMaxConnsPerIP     = 32
	defaultMaxUploads        = 1000
	defaultListWalkLimit     = 100000
	defaultReadHeaderTimeout = 10 * time.Second
	defaultIdleTimeout       = 60 * time.Second
	defaultBodyIdleTimeout   = 60 * time.Second
	defaultShutdownTimeout   = 5 * time.Second
	defaultMaxClockSkew      = 15 * time.Minute
	defaultETagEntries       = 65536
	rawBodySlack             = 1 << 20 // aws-chunked framing on top of the decoded size
)

// withDefaults is cfg with every zero field set to its default.
func (cfg Config) withDefaults() Config {
	cfg.Region = orDefault(cfg.Region, defaultRegion)
	cfg.MaxObjectSize = orDefault(cfg.MaxObjectSize, defaultMaxObjectSize)
	cfg.MaxPartSize = orDefault(cfg.MaxPartSize, defaultMaxPartSize)
	cfg.MinPartSize = orDefault(cfg.MinPartSize, defaultMinPartSize)
	cfg.MaxXMLBytes = orDefault(cfg.MaxXMLBytes, defaultMaxXMLBytes)
	cfg.MaxHeaderBytes = orDefault(cfg.MaxHeaderBytes, defaultMaxHeaderBytes)
	cfg.MaxConcurrent = orDefault(cfg.MaxConcurrent, defaultMaxConcurrent)
	cfg.MaxConns = orDefault(cfg.MaxConns, defaultMaxConns)
	cfg.MaxConnsPerIP = orDefault(cfg.MaxConnsPerIP, defaultMaxConnsPerIP)
	cfg.MaxUploads = orDefault(cfg.MaxUploads, defaultMaxUploads)
	cfg.ListWalkLimit = orDefault(cfg.ListWalkLimit, defaultListWalkLimit)
	cfg.ReadHeaderTimeout = orDefault(cfg.ReadHeaderTimeout, defaultReadHeaderTimeout)
	cfg.IdleTimeout = orDefault(cfg.IdleTimeout, defaultIdleTimeout)
	cfg.BodyIdleTimeout = orDefault(cfg.BodyIdleTimeout, defaultBodyIdleTimeout)
	cfg.ShutdownTimeout = orDefault(cfg.ShutdownTimeout, defaultShutdownTimeout)
	cfg.MaxClockSkew = orDefault(cfg.MaxClockSkew, defaultMaxClockSkew)
	if cfg.Now == nil {
		cfg.Now = time.Now
	}
	return cfg
}

// server is the S3 endpoint: the concurrency slots, the signature check
// and the operation router, in front of the handlers.
type server struct {
	cfg      Config
	log      *slog.Logger
	verifier requestVerifier
	routes   operationRouter
	slots    chan struct{}
}

// New is an S3 server for cfg (defaults filled in) over deps. Multipart
// upload state lives in each bucket's reserved area (see multipart.go) and
// survives a restart; the MD5 ETags of objects written here are kept in
// memory (see etags.go).
func New(cfg Config, deps Deps) Server {
	cfg = cfg.withDefaults()
	log := deps.Log
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	e := &env{
		cfg:     cfg,
		buckets: &shareBuckets{dir: deps.Directory},
		etags:   newETagCache(defaultETagEntries),
		uploads: newUploadRegistry(cfg.MaxUploads, cfg.Now),
	}
	return &server{
		cfg: cfg, log: log, verifier: newSigVerifier(deps.Auth, cfg),
		routes: newRoutes(e), slots: make(chan struct{}, cfg.MaxConcurrent),
	}
}

// Serve answers on ln until ctx ends. The serving goroutine is owned here:
// it ends when the http.Server is shut down (graceful for ShutdownTimeout,
// then every connection closed), and Serve waits for it and for every
// request still in flight before returning.
func (s *server) Serve(ctx context.Context, ln net.Listener) error {
	srv := s.httpServer(ctx)
	lim := newLimitListener(ln, s.cfg.MaxConns, s.cfg.MaxConnsPerIP)
	done := make(chan error, 1) // buffered: the goroutine never waits for Serve to read it
	go func() { done <- srv.Serve(lim) }()
	select {
	case <-ctx.Done():
		s.shutdown(ctx, srv)
		if err := <-done; err != nil && !errors.Is(err, http.ErrServerClosed) {
			s.log.Debug("s3 serve ended", "err", err.Error())
		}
		s.drain()
		return nil
	case err := <-done:
		s.drain()
		if errors.Is(err, http.ErrServerClosed) {
			return nil
		}
		return err
	}
}

// httpServer is the net/http server with fssd's limits. There is no
// whole-request read or write timeout — a 5 GiB upload to an SD card takes
// minutes — so bodies get per-read and per-write idle deadlines instead.
func (s *server) httpServer(ctx context.Context) *http.Server {
	return &http.Server{
		Handler:           s,
		ReadHeaderTimeout: s.cfg.ReadHeaderTimeout,
		IdleTimeout:       s.cfg.IdleTimeout,
		MaxHeaderBytes:    s.cfg.MaxHeaderBytes,
		ErrorLog:          slog.NewLogLogger(s.log.Handler(), slog.LevelDebug),
		BaseContext:       func(net.Listener) context.Context { return ctx },
	}
}

// shutdown stops accepting, waits ShutdownTimeout for requests in flight,
// then closes every connection.
func (s *server) shutdown(ctx context.Context, srv *http.Server) {
	sctx, cancel := context.WithTimeout(context.WithoutCancel(ctx), s.cfg.ShutdownTimeout)
	defer cancel()
	if err := srv.Shutdown(sctx); err != nil {
		_ = srv.Close()
	}
}

// drain waits until no handler holds a slot (they end quickly once their
// connections are closed), bounded by ShutdownTimeout, then gives the
// slots back so the same Server can Serve again on another listener.
func (s *server) drain() {
	deadline := time.NewTimer(s.cfg.ShutdownTimeout)
	defer deadline.Stop()
	held := 0
	defer func() {
		for range held {
			<-s.slots
		}
	}()
	for range cap(s.slots) {
		select {
		case s.slots <- struct{}{}:
			held++
		case <-deadline.C:
			return
		}
	}
}

// ServeHTTP answers one request: a slot, the signature, the operation.
func (s *server) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	sw := &statusWriter{ResponseWriter: w}
	c := &call{ctx: r.Context(), w: sw, r: r, id: newRequestID(), bodySize: -1}
	sw.Header().Set("X-Amz-Request-Id", c.id)
	if !s.acquire() {
		writeError(c, errSlowDown)
		return
	}
	defer s.release()
	err := s.handle(c)
	if err != nil && !sw.wrote {
		writeError(c, asS3Error(err))
	}
	s.logCall(c, sw.status, err)
}

func (s *server) acquire() bool {
	select {
	case s.slots <- struct{}{}:
		return true
	default:
		return false
	}
}

func (s *server) release() { <-s.slots }

// handle verifies the request and runs its operation. A streaming body's
// signing key is zeroed when the request ends, whatever happened.
func (s *server) handle(c *call) error {
	q, err := parseRawQuery(c.r.URL.RawQuery)
	if err != nil {
		return err
	}
	c.query = q
	if err := s.locate(c); err != nil {
		return err
	}
	who, spec, err := s.verifier.authenticate(c.ctx, c.r, q)
	if err != nil {
		return err
	}
	defer zeroSpec(spec)
	c.who = who
	if err := s.attachBody(c, spec); err != nil {
		return err
	}
	h, err := s.routes.handler(c.r.Method, c.bucket, c.key, q, c.r.Header)
	if err != nil {
		return err
	}
	return h.serve(c)
}

// locate is the request's bucket and key, virtual-host or path style.
func (s *server) locate(c *call) error {
	if b, ok := vhostBucket(c.r.Host, s.cfg.Domain); ok {
		c.bucket, c.key = b, strings.TrimPrefix(c.r.URL.Path, "/")
	} else {
		c.bucket, c.key = splitBucketKey(c.r.URL.Path)
	}
	if c.bucket != "" && !validBucket(c.bucket) {
		return errInvalidBucket
	}
	if c.key != "" && !validKey(c.key) {
		return errInvalidKey
	}
	return nil
}

// attachBody bounds the raw body (decoded maximum plus framing), gives it
// an idle deadline and decodes it as the signature declared.
func (s *server) attachBody(c *call, spec payloadSpec) error {
	limit := max(s.cfg.MaxObjectSize, s.cfg.MaxPartSize)
	ctl := http.NewResponseController(c.w)
	raw := &deadlineBody{rc: c.r.Body, ctl: ctl, idle: s.cfg.BodyIdleTimeout}
	c.r.Body = http.MaxBytesReader(c.w, raw, limit+limit/16+rawBodySlack)
	body, size, err := openBody(c.r, spec)
	if err != nil {
		return err
	}
	c.body, c.bodySize = body, size
	return nil
}

// logCall records one request: never its query (a presigned credential),
// its headers (the Authorization) or its body.
func (s *server) logCall(c *call, status int, err error) {
	attrs := []any{"id", c.id, "method", c.r.Method, "bucket", c.bucket, "user", c.who.User, "status", status}
	if err != nil {
		se := asS3Error(err)
		attrs = append(attrs, "code", se.Code)
		if se == errInternal {
			attrs = append(attrs, "cause", err.Error())
		}
	}
	s.log.Debug("s3 request", attrs...)
}

// zeroSpec zeroes a streaming body's signing key (Rule 22).
func zeroSpec(spec payloadSpec) {
	if spec.signing != nil {
		zeroBytes(spec.signing.key)
	}
}

// newRequestID is a request's x-amz-request-id.
func newRequestID() string {
	var b [8]byte
	_, _ = rand.Read(b[:])
	return strings.ToUpper(hex.EncodeToString(b[:]))
}

// statusWriter remembers whether and what a handler answered.
type statusWriter struct {
	http.ResponseWriter
	status int
	wrote  bool
}

func (w *statusWriter) WriteHeader(code int) {
	if !w.wrote {
		w.status, w.wrote = code, true
	}
	w.ResponseWriter.WriteHeader(code)
}

func (w *statusWriter) Write(p []byte) (int, error) {
	if !w.wrote {
		w.status, w.wrote = http.StatusOK, true
	}
	return w.ResponseWriter.Write(p)
}

// Unwrap lets http.ResponseController reach the connection's deadlines.
func (w *statusWriter) Unwrap() http.ResponseWriter { return w.ResponseWriter }

// deadlineBody is a request body whose every read must make progress within
// idle: a client that stalls mid-upload loses its connection instead of
// holding a slot forever (slowloris).
type deadlineBody struct {
	rc   io.ReadCloser
	ctl  *http.ResponseController
	idle time.Duration
}

func (d *deadlineBody) Read(p []byte) (int, error) {
	_ = d.ctl.SetReadDeadline(time.Now().Add(d.idle))
	return d.rc.Read(p)
}

func (d *deadlineBody) Close() error { return d.rc.Close() }
