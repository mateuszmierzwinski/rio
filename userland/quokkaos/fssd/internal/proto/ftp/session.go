package ftp

import (
	"bufio"
	"context"
	"errors"
	"net"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// session is one control connection. Its goroutine (the control loop, owned
// by Serve) reads and dispatches commands; at most one transfer goroutine
// runs beside it at a time, owned by the session and tracked by wg.
//
// Only the control loop touches the fields below mu's block; the transfer
// goroutine is handed what it needs (job, opener) and shares only the reply
// writer, which mu protects.
type session struct {
	sessionEnv
	ctx     context.Context
	conn    net.Conn
	in      *lineReader
	mu      sync.Mutex // protects out
	out     *bufio.Writer
	peer    net.IP
	local   net.IP
	loginBy time.Time
	wg      sync.WaitGroup // the transfer goroutine

	user       string
	who        auth.Principal
	loggedIn   bool
	failures   int
	cwd        string
	rest       int64
	renameFrom *target
	data       dataOpener
	epsvAll    bool
	xfer       *transfer
	closing    bool
}

// newSession is a session on c from peer, not yet signed in, at "/".
func newSession(ctx context.Context, env sessionEnv, c net.Conn, peer net.IP) *session {
	return &session{
		sessionEnv: env, ctx: ctx, conn: c, peer: peer,
		in:      newLineReader(bufio.NewReader(c), maxLineBytes),
		out:     bufio.NewWriter(c),
		local:   remoteIP(c.LocalAddr()),
		loginBy: time.Now().Add(env.cfg.LoginTimeout),
		cwd:     "/",
	}
}

// run is the control loop: greet, then read and dispatch until the client
// quits, breaks a limit or ctx ends (the AfterFunc closes the connection,
// which ends the read).
func (s *session) run() {
	stop := context.AfterFunc(s.ctx, func() { _ = s.conn.Close() })
	defer stop()
	defer s.shutdown()
	s.reply(220, msgBanner)
	for !s.closing {
		line, err := s.readCommand()
		if err != nil {
			s.readFailed(err)
			return
		}
		s.dispatch(line)
	}
}

// readCommand reads the next line under the idle (and, before login, the
// login) deadline. While a transfer runs, an idle control connection is
// normal, so a timeout then only re-arms the deadline.
func (s *session) readCommand() ([]byte, error) {
	for {
		_ = s.conn.SetReadDeadline(s.readDeadline())
		line, err := s.in.readLine()
		if err != nil && isTimeout(err) && s.transferActive() && s.ctx.Err() == nil {
			continue
		}
		return line, err
	}
}

// readDeadline is when the next whole command line must have arrived.
func (s *session) readDeadline() time.Time {
	d := time.Now().Add(s.cfg.IdleTimeout)
	if !s.loggedIn {
		return earliest(d, s.loginBy)
	}
	return d
}

// readFailed says goodbye to a client that broke a limit.
func (s *session) readFailed(err error) {
	switch {
	case errors.Is(err, errLineTooLong):
		s.log.Warn("ftp: command line too long", "from", s.peer.String())
		s.reply(500, msgLineTooLong)
	case isTimeout(err) && s.ctx.Err() == nil:
		s.reply(421, msgTimeout)
	}
}

// dispatch parses one line and runs its command, enforcing login; the line
// buffer is wiped first so a password does not stay in it.
func (s *session) dispatch(line []byte) {
	verb, arg, err := parseCommand(line)
	s.in.wipe()
	if err != nil {
		s.reply(500, msgSyntax)
		return
	}
	h, ok := s.commands[verb]
	switch {
	case !ok:
		s.reply(502, msgNotImplemented)
	case !s.loggedIn && !s.preAuth[verb]:
		s.reply(530, msgLoginFirst)
	default:
		if !runsDuringTransfer(verb) {
			s.awaitTransfer()
		}
		h.handle(s, arg)
	}
	s.clearPending(verb)
}

// clearPending drops REST and RNFR state unless the command just run set
// it: RNFR must be followed at once by RNTO, and REST by its transfer —
// with only the data-connection setup clients send in between.
func (s *session) clearPending(verb string) {
	if !keepsRest(verb) {
		s.rest = 0
	}
	if verb != "RNFR" {
		s.renameFrom = nil
	}
}

// login signs the session in as who.
func (s *session) login(who auth.Principal) {
	s.who, s.loggedIn, s.cwd = who, true, "/"
	s.log.Info("ftp: login", "user", who.User, "from", s.peer.String())
}

// shutdown stops a running transfer, waits for its goroutine, and releases
// the data reservation and the control connection.
func (s *session) shutdown() {
	s.abortTransfer()
	s.wg.Wait()
	s.closeData()
	_ = s.conn.Close()
}

// setData replaces the prepared data connection.
func (s *session) setData(d dataOpener) {
	s.closeData()
	s.data = d
}

// takeData hands the prepared data connection to a transfer.
func (s *session) takeData() dataOpener {
	d := s.data
	s.data = nil
	return d
}

// closeData releases a prepared, unused data connection.
func (s *session) closeData() {
	if s.data != nil {
		s.data.close()
		s.data = nil
	}
}
