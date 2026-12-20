package shell

import (
	"context"
	"errors"
	"maps"
	"slices"
	"strings"
	"sync/atomic"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// forkSubshell is a copy of the shell to run a subshell in — the in-process
// stand-in for fork(2), which a Go program cannot do. Changes it makes to
// variables, functions, the directory or traps stay in it.
func (s *Shell) forkSubshell() (*Shell, error) {
	if s.depth+1 > s.limits.MaxDepth {
		s.errorf("%s", errTooDeep)
		return nil, s.fatal(1)
	}
	c := *s
	c.vars = s.vars.clone()
	c.funcs = maps.Clone(s.funcs)
	c.opts = maps.Clone(s.opts)
	c.params = slices.Clone(s.params)
	c.traps = s.traps.forSubshell()
	c.jobs = newJobTable()
	c.subshell = true
	c.depth = s.depth + 1
	c.onStart = nil
	c.killCode = new(atomic.Int32)
	c.ctx, c.cancel = context.WithCancel(s.ctx)
	return &c, nil
}

// runAsChild runs body as the whole life of a subshell: exit ends only it,
// and its EXIT trap runs at the end.
func (s *Shell) runAsChild(body func() error) {
	defer s.cancel()
	err := body()
	var ex *exitError
	var ret *returnError
	switch {
	case errors.As(err, &ex):
		s.status = ex.code
	case errors.As(err, &ret):
		s.status = ret.code
	}
	s.runExitTrap()
}

// breakPipe ends the subshell whose output nobody reads any more, as
// SIGPIPE would end a process.
func (s *Shell) breakPipe() { s.kill(141) }

// kill cancels the subshell; it ends at its next checkpoint with status.
func (s *Shell) kill(status int) {
	s.killCode.CompareAndSwap(0, int32(status)) // #nosec G115 -- 128 plus a signal number
	s.cancel()
}

// killedStatus is the status a cancelled shell ends with.
func (s *Shell) killedStatus() int {
	if code := s.killCode.Load(); code != 0 {
		return int(code)
	}
	return 143
}

// runSubshell runs ( list ). Its background jobs outlive it, as processes
// would: they end with the shell around it at the latest.
func (s *Shell) runSubshell(stmts []*syntax.Stmt) error {
	sub, err := s.forkSubshell()
	if err != nil {
		return err
	}
	if sub.jobBase == nil {
		sub.jobBase = s.ctx
	}
	sub.runAsChild(func() error { return sub.runStmts(stmts) })
	s.status = sub.status
	return nil
}

// commandSubst runs $(…) and returns its output without trailing newlines.
// The output is bounded by Limits.MaxValue. A background job in it ends with
// it, for nobody reads what it would still write.
func (s *Shell) commandSubst(stmts []*syntax.Stmt) (string, error) {
	sub, err := s.forkSubshell()
	if err != nil {
		return "", err
	}
	sub.jobBase = nil
	buf := &limitBuffer{max: s.limits.MaxValue}
	sub.fds[1] = writerEntry(buf)
	sub.runAsChild(func() error { return sub.runStmts(stmts) })
	s.substStatus = sub.status
	if buf.tooLarge() {
		s.errorf("command substitution: %s", errTooLarge)
		return "", s.fatal(1)
	}
	return strings.TrimRight(buf.String(), "\n"), nil
}
