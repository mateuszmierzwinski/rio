package shell

import (
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/pattern"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// runCompound runs a compound command under its redirections.
func (s *Shell) runCompound(cc *syntax.CompoundCommand) error {
	return s.withRedirs(cc.Redirs, func() error { return cc.Body.Accept(executor{s}) })
}

func (x executor) VisitBraceGroup(c *syntax.BraceGroup) error { return x.s.runStmts(c.Stmts) }
func (x executor) VisitSubshell(c *syntax.Subshell) error     { return x.s.runSubshell(c.Stmts) }
func (x executor) VisitIf(c *syntax.IfClause) error           { return x.s.runIf(c) }
func (x executor) VisitFor(c *syntax.ForClause) error         { return x.s.runFor(c) }
func (x executor) VisitLoop(c *syntax.LoopClause) error       { return x.s.runLoop(c) }
func (x executor) VisitCase(c *syntax.CaseClause) error       { return x.s.runCase(c) }

// runIf runs the body of the first branch whose condition succeeds, or the
// else part; with neither, the status is 0.
func (s *Shell) runIf(ic *syntax.IfClause) error {
	for _, b := range ic.Branches {
		ok, err := s.condition(b.Cond)
		if err != nil {
			return err
		}
		if ok {
			return s.runStmts(b.Body)
		}
	}
	if ic.Else != nil {
		return s.runStmts(ic.Else)
	}
	s.status = 0
	return nil
}

// condition runs a condition list, where set -e does not apply, and
// reports whether it succeeded.
func (s *Shell) condition(stmts []*syntax.Stmt) (bool, error) {
	s.noErrexit++
	defer func() { s.noErrexit-- }()
	err := s.runStmts(stmts)
	return s.status == 0, err
}

// runLoop runs a while or until loop. Its status is the last body's, 0 when
// the body never ran.
func (s *Shell) runLoop(lc *syntax.LoopClause) error {
	s.loopDepth++
	defer func() { s.loopDepth-- }()
	status := 0
	for {
		ok, err := s.condition(lc.Cond)
		if stop, err := loopOutcome(err); stop || err != nil {
			return err
		}
		if ok == lc.Until {
			break
		}
		err = s.runStmts(lc.Body)
		status = s.status
		if stop, err := loopOutcome(err); stop || err != nil {
			return err
		}
	}
	s.status = status
	return nil
}

// runFor runs the body once per word (the positional parameters when there
// is no `in`).
func (s *Shell) runFor(fc *syntax.ForClause) error {
	items, err := s.forItems(fc)
	if err != nil {
		return err
	}
	s.loopDepth++
	defer func() { s.loopDepth-- }()
	s.status = 0
	for _, item := range items {
		if err := s.setVar(fc.Var, item); err != nil {
			s.errorf(msgNamed, fc.Var, err)
			return s.fatal(1)
		}
		err := s.runStmts(fc.Body)
		if stop, err := loopOutcome(err); stop || err != nil {
			return err
		}
	}
	return nil
}

// forItems are the words a for loop iterates.
func (s *Shell) forItems(fc *syntax.ForClause) ([]string, error) {
	if !fc.InList {
		return append([]string(nil), s.params...), nil
	}
	return s.expandFields(fc.Items)
}

// loopOutcome settles how one pass of a loop ended: stop says the loop is
// over; out is what to pass upward (a break or continue for an outer loop,
// or any other flow).
func loopOutcome(err error) (stop bool, out error) {
	var le *loopError
	if !errors.As(err, &le) {
		return err != nil, err
	}
	if le.n > 1 {
		le.n--
		return true, le
	}
	return le.brk, nil
}

// runCase runs the body of the first item with a pattern matching the word.
func (s *Shell) runCase(cc *syntax.CaseClause) error {
	word, err := s.expandString(s.tilde(cc.Word))
	if err != nil {
		return err
	}
	for _, item := range cc.Items {
		matched, err := s.caseMatches(item, word)
		if err != nil {
			return err
		}
		if matched {
			s.status = 0
			return s.runStmts(item.Body)
		}
	}
	s.status = 0
	return nil
}

// caseMatches reports whether any of an item's patterns matches word.
func (s *Shell) caseMatches(item *syntax.CaseItem, word string) (bool, error) {
	for _, p := range item.Patterns {
		pat, err := s.expandPattern(p)
		if err != nil {
			return false, err
		}
		if pattern.Match(pat, word) {
			return true, nil
		}
	}
	return false, nil
}
