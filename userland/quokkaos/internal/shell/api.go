package shell

import (
	"fmt"
	"io"
	"slices"
)

// This file is the shell's API for programs that embed it and add their own
// built-ins — openrc-run's helpers (einfo, checkpath, service_set_value …)
// read and set the script's variables through it.

// DefaultBuiltins is the full built-in table a Shell gets when its Config
// names none; an embedding program copies it and adds its own.
func DefaultBuiltins() map[string]Builtin { return builtinTable() }

// Var is a variable's value and whether it is set.
func (s *Shell) Var(name string) (string, bool) { return s.vars.get(name) }

// SetVar assigns a variable; a readonly one refuses.
func (s *Shell) SetVar(name, value string) error { return s.setVar(name, value) }

// ExportVar assigns a variable and exports it.
func (s *Shell) ExportVar(name, value string) error {
	if err := s.setVar(name, value); err != nil {
		return err
	}
	s.vars.declare(name).exported = true
	return nil
}

// HasFunction reports whether a shell function of that name is defined.
func (s *Shell) HasFunction(name string) bool { return s.funcs[name] != nil }

// Environ is the exported variables as KEY=VALUE: what a program started
// now would get.
func (s *Shell) Environ() []string { return s.vars.environ() }

// Dir is the shell's working directory.
func (s *Shell) Dir() string { return s.dir }

// Stdin is the shell's current standard input.
func (s *Shell) Stdin() io.Reader { return s.stdin() }

// Errorf prints an error the way the shell prints its own ("$0: line N: …").
func (s *Shell) Errorf(format string, args ...any) { s.errorf("%s", fmt.Sprintf(format, args...)) }

// RunProgram runs an external program by name (searched on PATH) with the
// shell's environment, directory and descriptors, and returns its status.
func (s *Shell) RunProgram(args []string) int {
	if len(args) == 0 {
		return 0
	}
	_ = s.runExternal(slices.Clone(args), nil)
	return s.status
}

// ErrWriter is the shell's current standard error.
func (s *Shell) ErrWriter() io.Writer { return s.fds.writer(2) }
