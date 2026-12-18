package sshd

import (
	"golang.org/x/crypto/ssh"
)

// sessionState is what a session's requests have set up so far.
type sessionState struct {
	ch      ssh.Channel
	env     []string
	term    *ptyRequest
	resize  chan WindowSize // buffered: the latest size waits for the terminal
	gone    chan struct{}   // closed when the request loop ends: the client has gone
	started bool
}

// requestHandler answers one kind of channel request.
type requestHandler interface {
	Handle(s *Server, st *sessionState, req *ssh.Request)
}

// requestHandlers are the session requests served; anything else (x11,
// agent forwarding) is refused. Read-only after initialisation.
var requestHandlers = map[string]requestHandler{
	"env": envHandler{}, "pty-req": ptyHandler{}, "window-change": resizeHandler{},
	"shell": shellHandler{}, "exec": execHandler{}, "subsystem": subsystemHandler{},
}

// session serves one session channel until it closes: env and a terminal
// are collected, the first shell, exec or subsystem request starts it, and
// window changes reach the terminal while the shell runs.
func (s *Server) session(ch ssh.Channel, reqs <-chan *ssh.Request) {
	st := &sessionState{ch: ch, resize: make(chan WindowSize, 1), gone: make(chan struct{})}
	defer func() {
		close(st.gone)
		_ = ch.Close()
	}()
	for req := range reqs {
		if h, ok := requestHandlers[req.Type]; ok {
			h.Handle(s, st, req)
		} else {
			reply(req, false)
		}
	}
}

type envHandler struct{}

func (envHandler) Handle(_ *Server, st *sessionState, req *ssh.Request) {
	st.env = appendEnv(st.env, req.Payload)
	reply(req, true)
}

// ptyHandler records the terminal a shell or exec will run on.
type ptyHandler struct{}

func (ptyHandler) Handle(_ *Server, st *sessionState, req *ssh.Request) {
	var p ptyRequest
	if st.started || ssh.Unmarshal(req.Payload, &p) != nil {
		reply(req, false)
		return
	}
	st.term = &p
	if p.Term != "" {
		st.env = append(st.env, "TERM="+p.Term)
	}
	reply(req, true)
}

// resizeHandler passes the newest window size on, replacing one the
// terminal has not taken yet.
type resizeHandler struct{}

func (resizeHandler) Handle(_ *Server, st *sessionState, req *ssh.Request) {
	var w windowChange
	if st.term == nil || ssh.Unmarshal(req.Payload, &w) != nil {
		reply(req, false)
		return
	}
	select {
	case <-st.resize:
	default:
	}
	st.resize <- sizeOf(w.Rows, w.Cols)
	reply(req, true)
}

type shellHandler struct{}

func (shellHandler) Handle(s *Server, st *sessionState, req *ssh.Request) {
	s.start(st, req, []string{"-i"})
}

type execHandler struct{}

func (execHandler) Handle(s *Server, st *sessionState, req *ssh.Request) {
	var r execRequest
	if ssh.Unmarshal(req.Payload, &r) != nil {
		reply(req, false)
		return
	}
	s.start(st, req, []string{"-c", r.Command})
}

type subsystemHandler struct{}

func (subsystemHandler) Handle(s *Server, st *sessionState, req *ssh.Request) {
	sub := s.subsystemFor(req.Payload)
	if sub == nil || st.started {
		reply(req, false)
		return
	}
	st.started = true
	reply(req, true)
	go s.serveSubsystem(st.ch, sub) // ends with the subsystem; it closes the channel's output
}

// start runs the shell once per session, on its own goroutine so that
// window changes are still served; the goroutine ends with the shell and
// closes the channel, which ends the session's request loop.
func (s *Server) start(st *sessionState, req *ssh.Request, args []string) {
	if st.started {
		reply(req, false)
		return
	}
	st.started = true
	reply(req, true)
	go func() {
		s.finish(st.ch, s.runShell(st, args))
		_ = st.ch.Close()
	}()
}

// runShell runs the shell on a terminal when one was asked for, else over
// the channel's streams.
func (s *Server) runShell(st *sessionState, args []string) int {
	if st.term != nil {
		return s.runner.RunOnTerminal(args, st.env, TerminalSession{
			Size: sizeOf(st.term.Rows, st.term.Cols), IO: st.ch, Resize: st.resize, Hangup: st.gone,
		})
	}
	return s.runner.Run(args, st.env, st.ch, st.ch, st.ch.Stderr())
}

// finish reports the shell's exit status and closes the channel's output.
func (s *Server) finish(ch ssh.Channel, status int) {
	_, _ = ch.SendRequest("exit-status", false, ssh.Marshal(exitStatus{Status: uint32(status & 0xff)})) // #nosec G115 -- masked to a byte
	_ = ch.CloseWrite()
}

// appendEnv keeps a client's env request when its name is safe to pass on.
func appendEnv(env []string, payload []byte) []string {
	var e envRequest
	if ssh.Unmarshal(payload, &e) != nil || !allowedEnv[e.Name] {
		return env
	}
	return append(env, e.Name+"="+e.Value)
}

// allowedEnv are the client variables a session may set (as OpenSSH's AcceptEnv).
var allowedEnv = map[string]bool{"LANG": true, "LC_ALL": true, "TERM": true, "TZ": true}

// reply answers a request that wants one.
func reply(req *ssh.Request, ok bool) {
	if req.WantReply {
		_ = req.Reply(ok, nil)
	}
}

// subsystemFor is the subsystem a request names, nil when none is offered.
func (s *Server) subsystemFor(payload []byte) Subsystem {
	var r subsystemRequest
	if ssh.Unmarshal(payload, &r) != nil {
		return nil
	}
	return s.subsystems[r.Name]
}

// serveSubsystem runs a subsystem on the channel and reports its end.
func (s *Server) serveSubsystem(ch ssh.Channel, sub Subsystem) {
	status := 0
	if err := sub.Serve(ch); err != nil {
		s.log.Printf("sshd: subsystem ended: %v", err)
		status = 1
	}
	s.finish(ch, status)
	_ = ch.Close()
}
