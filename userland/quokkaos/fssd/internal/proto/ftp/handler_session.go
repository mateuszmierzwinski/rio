package ftp

import (
	"errors"
	"sort"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// userCmd takes the user name for the PASS that follows. Anonymous access
// is refused outright; a signed-in session cannot change user.
type userCmd struct{}

func (userCmd) handle(s *session, arg string) {
	switch {
	case s.loggedIn:
		s.reply(530, msgCannotChange)
	case isAnonymous(arg):
		s.reply(530, msgNoAnonymous)
	case len(arg) > maxUserBytes:
		s.reply(501, msgArgSyntax)
	default:
		s.user = arg
		s.reply(331, msgNeedPassword)
	}
}

// passCmd checks the password through the Authenticator. The password is
// passed on and never stored, logged or echoed.
type passCmd struct{}

func (passCmd) handle(s *session, arg string) {
	if s.loggedIn {
		s.reply(503, msgAlreadyIn)
		return
	}
	if s.user == "" {
		s.reply(503, msgUserFirst)
		return
	}
	who, err := s.auth.Password(s.ctx, s.user, arg, ipKey(s.peer))
	s.signInResult(who, err)
}

// signInResult acts on the Authenticator's answer: a lockout or a server
// fault closes the connection, a wrong password is answered late.
func (s *session) signInResult(who auth.Principal, err error) {
	switch {
	case err == nil:
		s.login(who)
		s.reply(230, msgLoggedIn)
	case errors.Is(err, auth.ErrLocked):
		s.log.Warn("ftp: login locked out", "user", s.user, "from", ipKey(s.peer))
		s.reply(421, msgLocked)
		s.closing = true
	case errors.Is(err, auth.ErrDenied):
		s.loginFailed()
	default:
		s.log.Error("ftp: authenticator failed", "from", ipKey(s.peer))
		s.reply(421, msgUnavailable)
		s.closing = true
	}
}

// loginFailed answers a wrong password after FailDelay (a brute-force guess
// costs time), and closes the connection after MaxLoginFailures.
func (s *session) loginFailed() {
	s.log.Warn("ftp: login failed", "user", s.user, "from", ipKey(s.peer))
	s.user = ""
	s.failures++
	if !sleepCtx(s.ctx, s.cfg.FailDelay) {
		s.closing = true
		return
	}
	if s.failures >= s.cfg.MaxLoginFailures {
		s.reply(421, msgTooManyFails)
		s.closing = true
		return
	}
	s.reply(530, msgLoginIncorrect)
}

// quitCmd ends the session, aborting a running transfer first.
type quitCmd struct{}

func (quitCmd) handle(s *session, _ string) {
	s.abortTransfer()
	s.reply(221, msgGoodbye)
	s.closing = true
}

// featCmd lists the extensions (RFC 2389).
type featCmd struct{ features []string }

func (f featCmd) handle(s *session, _ string) {
	s.replyLines(211, "Features:", f.features, "End")
}

// featureList is the FEAT body; EPRT only when active mode is enabled.
func featureList(allowActive bool) []string {
	f := []string{"EPSV", "MDTM", "MLST type*;size*;modify*;perm*;", "PASV", "REST STREAM", "SIZE", "TVFS", "UTF8"}
	if allowActive {
		f = append([]string{"EPRT"}, f...)
	}
	return f
}

// optsCmd accepts OPTS UTF8 (always on) and OPTS MLST (all facts, always).
type optsCmd struct{}

func (optsCmd) handle(s *session, arg string) {
	opt, _, _ := strings.Cut(strings.ToUpper(arg), " ")
	switch opt {
	case "UTF8":
		s.reply(200, msgUTF8)
	case "MLST":
		s.reply(200, msgMLSTOpts)
	default:
		s.reply(501, msgUnsupported)
	}
}

// helpCmd lists the commands.
type helpCmd struct{}

func (helpCmd) handle(s *session, _ string) {
	verbs := make([]string, 0, len(s.commands))
	for v := range s.commands {
		verbs = append(verbs, v)
	}
	sort.Strings(verbs)
	s.replyLines(214, "The following commands are recognized:", []string{strings.Join(verbs, " ")}, "Help OK.")
}

// statCmd is the session's status, or a path's listing over the control
// connection (213). During a transfer it only says one is running.
type statCmd struct{}

func (statCmd) handle(s *session, arg string) {
	switch {
	case s.transferActive():
		s.reply(211, msgInProgress)
	case arg == "":
		s.replyLines(211, "FTP server status:",
			[]string{"Logged in as " + s.who.User, "TYPE: BINARY, MODE: Stream, STRU: File"}, "End of status")
	default:
		s.statPath(arg)
	}
}

// statPath sends a LIST of arg as a 213 multi-line reply.
func (s *session) statPath(arg string) {
	entries, err := s.listEntries(s.resolve(stripListOptions(arg)), true)
	if err != nil {
		s.replyError(err)
		return
	}
	s.replyLines(213, "Status follows:", listLines(entries, time.Now()), "End of status")
}

// typeCmd accepts ASCII and Image; both are served as stored (see the
// package comment).
type typeCmd struct{}

func (typeCmd) handle(s *session, arg string) {
	switch strings.ToUpper(arg) {
	case "A", "A N":
		s.reply(200, msgTypeA)
	case "I", "L 8":
		s.reply(200, msgTypeI)
	default:
		s.reply(504, msgUnsupported)
	}
}

// onlyValue accepts one value of a setting that has nothing else to offer
// (MODE S, STRU F).
type onlyValue struct {
	want string
	text string
}

func (o onlyValue) handle(s *session, arg string) {
	if !strings.EqualFold(arg, o.want) {
		s.reply(504, msgUnsupported)
		return
	}
	s.reply(200, o.text)
}
