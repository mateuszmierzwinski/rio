package rfb

import (
	"bufio"
	"context"
	"crypto/rand"
	"io"
	"net"
	"time"
)

const tileSize = 64 // pixels square: the grain of change detection

// session is one client, from the version exchange to the last message.
// It is owned by the goroutine Server starts for it and never shared.
type session struct {
	conn     net.Conn
	r        *bufio.Reader
	source   FrameSource
	secret   Secret
	locks    *lockout
	limits   Limits
	name     string
	pf       PixelFormat
	last     Frame
	sent     bool
	handlers map[byte]messageHandler
	input    InputSink // nil: view-only
}

func newSession(conn net.Conn, srv *server) *session {
	return &session{conn: conn, r: bufio.NewReader(conn), source: srv.source, secret: srv.secret,
		locks: srv.locks, limits: srv.limits, name: srv.name, pf: nativeFormat, handlers: messageHandlers,
		input: srv.input}
}

// handshake runs the version exchange, authentication and initialisation
// inside one deadline, so a client that stalls part-way cannot hold a
// session slot.
func (s *session) handshake() error {
	if err := s.conn.SetDeadline(time.Now().Add(s.limits.HandshakeWithin)); err != nil {
		return err
	}
	for _, step := range []func() error{s.exchangeVersion, s.authenticate, s.initialise} {
		if err := step(); err != nil {
			return err
		}
	}
	return s.conn.SetDeadline(time.Time{})
}

// exchangeVersion speaks 3.8 and accepts a client that does.
func (s *session) exchangeVersion() error {
	if _, err := io.WriteString(s.conn, protocolVersion); err != nil {
		return err
	}
	got := make([]byte, len(protocolVersion))
	if _, err := io.ReadFull(s.r, got); err != nil {
		return err
	}
	if string(got) != protocolVersion {
		return ErrVersion
	}
	return nil
}

// authenticate offers VNC authentication only, refuses an address that is
// locked out, and records the outcome against the client's address.
func (s *session) authenticate() error {
	host := remoteHost(s.conn)
	if s.locks.locked(host) {
		_ = writeRefusal(s.conn, ErrLockedOut)
		return ErrLockedOut
	}
	if err := s.chooseSecurity(); err != nil {
		return err
	}
	failure := s.challenge()
	if failure != nil {
		s.locks.failed(host)
	} else {
		s.locks.succeeded(host)
	}
	if err := writeSecurityResult(s.conn, failure); err != nil {
		return err
	}
	return failure
}

// chooseSecurity offers the one type and holds the client to it.
func (s *session) chooseSecurity() error {
	if err := writeSecurityTypes(s.conn); err != nil {
		return err
	}
	choice, err := s.r.ReadByte()
	if err != nil {
		return err
	}
	if choice != securityVNCAuth {
		_ = writeSecurityResult(s.conn, ErrSecurityType)
		return ErrSecurityType
	}
	return nil
}

// challenge sends sixteen random bytes and checks the client's answer
// against the password, read for this attempt and zeroed after it.
func (s *session) challenge() error {
	challenge, response := make([]byte, challengeBytes), make([]byte, challengeBytes)
	if _, err := rand.Read(challenge); err != nil {
		return err
	}
	if _, err := s.conn.Write(challenge); err != nil {
		return err
	}
	if _, err := io.ReadFull(s.r, response); err != nil {
		return err
	}
	password, err := s.secret.Password()
	defer clear(password)
	if err != nil || len(password) == 0 || !responseMatches(challenge, response, password) {
		return ErrAuthFailed
	}
	return nil
}

// initialise reads ClientInit (the shared flag: every session shares) and
// sends ServerInit.
func (s *session) initialise() error {
	if _, err := s.r.ReadByte(); err != nil {
		return err
	}
	frame, err := s.source.Snapshot()
	if err != nil {
		return err
	}
	if !fitsTheWire(frame) {
		return ErrTooLarge
	}
	s.last = frame
	return writeServerInit(s.conn, frame, s.name)
}

// serve reads and answers client messages until the client goes, sends
// something the protocol does not define, or the context ends.
func (s *session) serve(ctx context.Context) error {
	for ctx.Err() == nil {
		kind, err := s.r.ReadByte()
		if err != nil {
			return err
		}
		h, ok := s.handlers[kind]
		if !ok {
			return ErrMessageType
		}
		if err := h.handle(ctx, s); err != nil {
			return err
		}
	}
	return ctx.Err()
}

// remoteHost is the client's address without its port: the unit a
// lockout counts, since a new connection gets a new port.
func remoteHost(c net.Conn) string {
	host, _, err := net.SplitHostPort(c.RemoteAddr().String())
	if err != nil {
		return c.RemoteAddr().String()
	}
	return host
}
