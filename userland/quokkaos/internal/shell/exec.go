package shell

import (
	"errors"
	"io"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// executor runs commands for a shell; it is the syntax tree's visitor, kept
// apart from Shell so the visit methods are not part of Shell's API.
type executor struct{ s *Shell }

// runStmts runs statements in order until one ends the flow.
func (s *Shell) runStmts(stmts []*syntax.Stmt) error {
	for _, st := range stmts {
		if err := s.runStmt(st); err != nil {
			return err
		}
	}
	return nil
}

// runStmt runs one statement, in the background when it ended with &.
func (s *Shell) runStmt(st *syntax.Stmt) error {
	if err := s.checkpoint(); err != nil {
		return err
	}
	s.line = st.Line
	if s.opts[optNoexec] && !s.interactive {
		return nil // set -n: read the script, check its syntax, run nothing
	}
	if st.Background {
		return s.startBackground(st)
	}
	return s.runAndOr(st.AndOr)
}

// checkpoint is the safe point between commands: the step budget, a job
// that was killed or whose output pipe closed, and trapped signals.
func (s *Shell) checkpoint() error {
	if s.limits.MaxSteps > 0 && s.run.steps.Add(1) > s.limits.MaxSteps {
		return &exitError{code: 125}
	}
	if s.ctx.Err() != nil {
		return &exitError{code: s.killedStatus()}
	}
	return s.runPendingTraps()
}

// runAndOr runs pipelines joined by && and ||, each according to the status
// of what ran before it.
func (s *Shell) runAndOr(ao *syntax.AndOr) error {
	last := len(ao.Pipelines) - 1
	for i, pl := range ao.Pipelines {
		if i > 0 && (ao.Ops[i-1] == "&&") != (s.status == 0) {
			continue
		}
		if err := s.runPipelineChecked(pl, i == last); err != nil {
			return err
		}
	}
	return nil
}

// runPipelineChecked runs a pipeline and applies set -e to it. POSIX
// exempts every pipeline of an && / || list but the last, a negated one, and
// everything run where the exemption already holds (an if condition, a
// function called from an exempt place).
func (s *Shell) runPipelineChecked(pl *syntax.Pipeline, last bool) error {
	exempt := !last || pl.Negated
	if exempt {
		s.noErrexit++
		defer func() { s.noErrexit-- }()
	}
	if err := s.runPipeline(pl); err != nil {
		return err
	}
	if pl.Negated {
		s.status = boolStatus(s.status != 0)
	}
	if !exempt && s.noErrexit == 0 && s.opts[optErrexit] && s.status != 0 && triggersErrexit(pl) {
		return &exitError{code: s.status}
	}
	return nil
}

// runPipeline runs one command in this shell, or several connected by pipes.
func (s *Shell) runPipeline(pl *syntax.Pipeline) error {
	if len(pl.Cmds) == 1 {
		return s.runCommand(pl.Cmds[0])
	}
	return s.runPipe(pl.Cmds)
}

// runCommand runs a command of any kind. A command abandoned after a
// reported error just fails.
func (s *Shell) runCommand(c syntax.Command) error {
	err := c.Accept(executor{s})
	if errors.Is(err, errCommandFailed) {
		s.status = 1
		return nil
	}
	return err
}

func (x executor) VisitSimple(c *syntax.SimpleCommand) error     { return x.s.runSimple(c) }
func (x executor) VisitCompound(c *syntax.CompoundCommand) error { return x.s.runCompound(c) }

// VisitFuncDecl defines a function.
func (x executor) VisitFuncDecl(c *syntax.FuncDecl) error {
	x.s.funcs[c.Name] = c
	x.s.status = 0
	return nil
}

// runPipe runs each command of a pipeline in a subshell of its own,
// connected by OS pipes, and takes the last one's status. It owns one
// goroutine per command; each runs its command to the end and closes its
// pipe ends, and the WaitGroup is the rendezvous with all of them.
func (s *Shell) runPipe(cmds []syntax.Command) error {
	subs, err := s.pipelineShells(len(cmds))
	if err != nil {
		return err
	}
	ends, err := s.connect(subs)
	if err != nil {
		s.errorf("pipe: %s", errText(err))
		s.status = 1
		return nil
	}
	var wg sync.WaitGroup
	for i, c := range cmds {
		wg.Add(1)
		go runElement(&wg, subs[i], c, ends[i])
	}
	wg.Wait()
	s.status = subs[len(subs)-1].status
	return nil
}

// pipelineShells makes one subshell per pipeline command.
func (s *Shell) pipelineShells(n int) ([]*Shell, error) {
	subs := make([]*Shell, n)
	for i := range subs {
		sub, err := s.forkSubshell()
		if err != nil {
			return nil, err
		}
		subs[i] = sub
	}
	return subs, nil
}

// connect joins each subshell's output to the next one's input with a pipe
// and returns, per subshell, the pipe ends it must close when it finishes.
func (s *Shell) connect(subs []*Shell) ([][]io.Closer, error) {
	ends := make([][]io.Closer, len(subs))
	for i := 0; i < len(subs)-1; i++ {
		r, w, err := s.procs.Pipe()
		if err != nil {
			closeAll(flatten(ends))
			return nil, err
		}
		writer := subs[i]
		writer.fds[1] = &fdEntry{w: &pipeWriter{w: w, broken: writer.breakPipe}, file: w}
		subs[i+1].fds[0] = &fdEntry{r: r, file: r}
		ends[i] = append(ends[i], w)
		ends[i+1] = append(ends[i+1], r)
	}
	return ends, nil
}

// runElement runs one pipeline command in its subshell, then closes its
// pipe ends so its neighbours see end of file or a broken pipe.
func runElement(wg *sync.WaitGroup, sub *Shell, c syntax.Command, ends []io.Closer) {
	defer wg.Done()
	defer closeAll(ends)
	sub.runAsChild(func() error { return sub.runCommand(c) })
}

// triggersErrexit reports whether a failing pipeline ends the shell under
// set -e by itself. A compound command other than a subshell does not: its
// own statements were already subject to set -e as they ran.
func triggersErrexit(pl *syntax.Pipeline) bool {
	if len(pl.Cmds) > 1 {
		return true
	}
	cc, ok := pl.Cmds[0].(*syntax.CompoundCommand)
	if !ok {
		return true
	}
	_, sub := cc.Body.(*syntax.Subshell)
	return sub
}

// isFlow reports whether err is a control-flow outcome rather than a failure.
func isFlow(err error) bool {
	var ex *exitError
	var ret *returnError
	var lp *loopError
	return errors.As(err, &ex) || errors.As(err, &ret) || errors.As(err, &lp) || errors.Is(err, errAbort)
}
