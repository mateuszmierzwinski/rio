package rfb

import (
	"context"
	"errors"
	"net"
	"sync"
	"time"
)

type server struct {
	source FrameSource
	secret Secret
	name   string
	limits Limits
	locks  *lockout
	slots  chan struct{} // one token per session being served
	wg     sync.WaitGroup
	input  InputSink // nil: view-only
}

// NewServer serves `source` to clients that know `secret`'s password.
func NewServer(source FrameSource, secret Secret, name string, limits Limits) Server {
	return NewInteractiveServer(source, secret, name, limits, nil)
}

// NewInteractiveServer is NewServer whose logged-in viewers' pointer and keys
// reach `input` (plan E4.4); a nil input is view-only, as NewServer is. The
// sink is shared by every session and must take calls from several at once.
func NewInteractiveServer(source FrameSource, secret Secret, name string, limits Limits, input InputSink) Server {
	return &server{source: source, secret: secret, name: name, limits: limits,
		locks: newLockout(limits.FailuresAllowed, limits.LockoutFor, time.Now),
		slots: make(chan struct{}, limits.MaxSessions), input: input}
}

// Serve accepts until the context ends, then closes the listener and
// waits for every session to finish. A goroutine per session, owned by
// this call: each ends when its client goes or the context ends (its
// connection is closed under it), and the WaitGroup is its rendezvous.
func (s *server) Serve(ctx context.Context, l net.Listener) error {
	stop := context.AfterFunc(ctx, func() { _ = l.Close() })
	defer stop()
	for {
		conn, err := l.Accept()
		if err != nil {
			s.wg.Wait()
			if ctx.Err() != nil || errors.Is(err, net.ErrClosed) {
				return nil
			}
			return err
		}
		s.admit(ctx, conn)
	}
}

// admit serves the connection if a session slot is free, else turns it
// away at once: a flood of connections costs one write each, not a
// goroutine each.
func (s *server) admit(ctx context.Context, conn net.Conn) {
	select {
	case s.slots <- struct{}{}:
	default:
		_ = conn.SetDeadline(time.Now().Add(time.Second))
		_, _ = conn.Write([]byte(protocolVersion))
		_ = writeRefusal(conn, ErrBusy)
		_ = conn.Close()
		return
	}
	s.wg.Add(1)
	go s.run(ctx, conn)
}

// run is one session's goroutine (see Serve).
func (s *server) run(ctx context.Context, conn net.Conn) {
	defer s.wg.Done()
	defer func() { <-s.slots }()
	defer func() { _ = conn.Close() }()
	stop := context.AfterFunc(ctx, func() { _ = conn.Close() })
	defer stop()
	sess := newSession(conn, s)
	if sess.handshake() == nil {
		_ = sess.serve(ctx)
	}
}
