package shell

import (
	"errors"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/arith"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// arithVars gives arithmetic the shell's variables.
type arithVars struct{ s *Shell }

// Get is a variable's value; unset under set -u is an error.
func (a arithVars) Get(name string) (string, error) {
	v, ok := a.s.vars.get(name)
	if !ok && a.s.opts[optNounset] {
		return "", &unboundError{name: name}
	}
	return v, nil
}

// Set assigns a variable.
func (a arithVars) Set(name, value string) error {
	if err := a.s.setVar(name, value); err != nil {
		return &assignError{name: name, err: err}
	}
	return nil
}

// arithmetic expands the expression's text and evaluates it; an error ends
// the script, with bash's message.
func (s *Shell) arithmetic(w *syntax.Word) (int64, error) {
	expr, err := s.expandString(w)
	if err != nil {
		return 0, err
	}
	v, err := arith.Eval(expr, arithVars{s})
	if err != nil {
		s.arithError(expr, err)
		return 0, s.fatal(1)
	}
	return v, nil
}

// arithError prints why an expression failed.
func (s *Shell) arithError(expr string, err error) {
	var ub *unboundError
	var ae *assignError
	switch {
	case errors.As(err, &ub):
		s.errorf("%s", ub)
	case errors.As(err, &ae):
		s.errorf(msgNamed, ae.name, ae.err)
	default:
		s.errorf(msgNamed, expr, err)
	}
}
