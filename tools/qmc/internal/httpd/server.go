// Package httpd is the daemon's transport: enough of HTTP/1.1 to be
// driven by curl, by Go's own http.Client, and by nothing else.
//
// **Why not net/http.** The daemon runs on a from-scratch kernel that
// implements Linux's syscall ABI well enough for stock Go binaries, which
// is a different claim from "every corner of the standard library behaves".
// net/http fans out a goroutine per connection and keeps keep-alive timers
// and idle-connection state; boardfs already decided that concurrency
// under load is a second thing to trust on this kernel, and made the same
// call for the same reason. What is actually needed here is: read a request
// line, ignore the headers, answer one document, close. That is this file,
// and it is small enough to read in full before trusting it.
//
// Two consequences are deliberate. One connection is served at a time, so
// a slow client would block the daemon — which is why every connection
// carries a deadline rather than being allowed to wait. And no Date header
// is sent: the VisionFive 2 has no real-time clock, and HTTP forbids an
// origin server without a reliable clock from inventing one.
package httpd

import (
	"bufio"
	"io"
	"net"
	"sync/atomic"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/api"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// server is the Service port's implementation.
//
// closed is atomic because Close is called from the signal handler's
// goroutine while Serve is blocked in Accept: it is the one piece of state
// two goroutines touch, and it decides whether a failed Accept is a fault
// or a deliberate shutdown.
type server struct {
	listener net.Listener
	handler  api.Handler
	timeout  time.Duration
	closed   atomic.Bool
}

// New wires a listener to a handler and returns the Service port. The
// timeout is the whole life of one connection — read and write — because
// every request here is one line and one small document, so there is no
// legitimate reason for either half to take longer.
func New(listener net.Listener, handler api.Handler, timeout time.Duration) Service {
	return &server{listener: listener, handler: handler, timeout: timeout}
}

// Serve accepts connections until Close, answering one at a time.
//
// An Accept failure after Close is the shutdown, not an error. An Accept
// failure before it ends Serve: on this daemon a listener that cannot
// accept is not a condition worth limping through, and the operator needs
// to see it in the start-up console rather than in a loop.
func (s *server) Serve() error {
	for {
		conn, err := s.listener.Accept()
		if err != nil {
			if s.closed.Load() {
				return nil
			}
			return err
		}
		s.ServeOne(conn)
	}
}

// Close stops Serve. Calling it twice is harmless.
func (s *server) Close() error {
	s.closed.Store(true)
	return s.listener.Close()
}

// ServeOne answers one connection and closes it.
//
// The deadline is set before a single byte is read, so a client that
// connects and says nothing costs the daemon one timeout rather than its
// whole availability. A refusal is still written where it can be: a client
// that gets no answer cannot tell a bad request from a dead board.
func (s *server) ServeOne(conn net.Conn) {
	defer func() { _ = conn.Close() }()
	_ = conn.SetDeadline(time.Now().Add(s.timeout))
	reader := bufio.NewReaderSize(conn, MaxLine)
	req, err := readRequest(reader)
	if err != nil {
		s.refuse(conn, err)
		return
	}
	path, err := pathOf(req.target)
	if err != nil {
		s.refuse(conn, err)
		return
	}
	_ = writeResponse(conn, s.handler.Handle(api.Request{Method: req.method, Path: path}))
}

// refuse answers a request that never reached the controller, with the
// status its fault deserves. It is written here rather than by the
// controller because at this point there is no parsed request to hand it.
func (s *server) refuse(w io.Writer, err error) {
	_ = writeResponse(w, api.Response{
		Status:      statusFor(err),
		ContentType: proto.ContentType,
		Body:        faultBody(err),
	})
}
