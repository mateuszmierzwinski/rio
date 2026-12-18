package shell

import (
	"errors"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// specialBuiltins are POSIX's special built-ins: found before functions,
// their prefix assignments persist, and their errors end a script.
var specialBuiltins = map[string]bool{
	":": true, ".": true, "break": true, "continue": true, "eval": true, "exec": true, "exit": true,
	"export": true, "readonly": true, "return": true, "set": true, "shift": true, "times": true,
	"trap": true, "unset": true,
}

// fallbackBuiltins are the shell's own small versions of commands
// /bin/coreutils provides in full. Each runs only when no program of that
// name is on PATH: a board without coreutils still has ls and cat, and one
// with it gets GNU's options (`ls -lh`, `sort -k2n`, `date -d`).
var fallbackBuiltins = map[string]bool{
	"ls": true, "cat": true, "cp": true, "mv": true, "rm": true, "mkdir": true, "rmdir": true, "touch": true,
	"chmod": true, "ln": true, "env": true, "sleep": true, "df": true, "uname": true, "head": true, "tail": true,
	"date": true,
}

// builtinFor is the built-in that runs for name, and whether there is one:
// none for a fallback built-in whose program is on PATH.
func (s *Shell) builtinFor(name string) (Builtin, bool) {
	b, ok := s.builtins[name]
	if ok && fallbackBuiltins[name] {
		if _, onPath := s.searchPath(name); onPath {
			return nil, false
		}
	}
	return b, ok
}

// runSimple expands and runs a simple command.
func (s *Shell) runSimple(sc *syntax.SimpleCommand) error {
	s.line = sc.Line
	s.substStatus = -1
	args, err := s.expandFields(sc.Args)
	if err != nil {
		return err
	}
	assigns, err := s.expandAssigns(sc.Assigns)
	if err != nil {
		return err
	}
	s.trace(assigns, args)
	if len(args) == 0 {
		return s.runAssignOnly(sc, assigns)
	}
	return s.dispatch(sc.Redirs, args, assigns, false)
}

// expandAssigns expands the values of NAME=value words.
func (s *Shell) expandAssigns(as []*syntax.Assign) ([]assignment, error) {
	out := make([]assignment, 0, len(as))
	for _, a := range as {
		v, err := s.expandString(s.tildeAssign(a.Value))
		if err != nil {
			return nil, err
		}
		out = append(out, assignment{name: a.Name, value: v})
	}
	return out, nil
}

// runAssignOnly is a command of assignments and redirections alone: the
// assignments stay, and the status is that of the last command
// substitution (0 when there was none).
func (s *Shell) runAssignOnly(sc *syntax.SimpleCommand, assigns []assignment) error {
	if err := s.assignAll(assigns); err != nil {
		return err
	}
	status := max(s.substStatus, 0)
	undo, err := s.redirect(sc.Redirs)
	if err != nil {
		return s.redirFailed(err, false)
	}
	undo()
	s.status = status
	return nil
}

// assignAll sets each variable; a readonly one is fatal.
func (s *Shell) assignAll(assigns []assignment) error {
	for _, a := range assigns {
		if err := s.setVar(a.name, a.value); err != nil {
			s.errorf(msgNamed, a.name, err)
			return s.fatal(1)
		}
	}
	return nil
}

// setVar assigns a variable (exported as well under set -a).
func (s *Shell) setVar(name, value string) error {
	if len(value) > s.limits.MaxValue {
		return errTooLarge
	}
	return s.vars.set(name, value, s.opts[optAllexport])
}

// dispatch runs a command by name in POSIX's order: special built-ins,
// functions, other built-ins, then programs on PATH. skipFuncs is `command`.
func (s *Shell) dispatch(redirs []*syntax.Redirect, args []string, assigns []assignment, skipFuncs bool) error {
	name := args[0]
	b, isBuiltin := s.builtinFor(name)
	switch {
	case isBuiltin && specialBuiltins[name] && !skipFuncs:
		return s.runSpecial(redirs, b, args, assigns)
	case s.funcs[name] != nil && !skipFuncs:
		fn := s.funcs[name]
		return s.withRedirs(redirs, func() error {
			return s.withTempAssigns(assigns, func() error { return s.callFunction(fn, args) })
		})
	case isBuiltin:
		return s.withRedirs(redirs, func() error {
			return s.withTempAssigns(assigns, func() error { return s.callBuiltin(b, args) })
		})
	}
	return s.withRedirs(redirs, func() error { return s.runExternal(args, assigns) })
}

// runSpecial runs a special built-in: its assignments persist, and a
// redirection error ends a script.
func (s *Shell) runSpecial(redirs []*syntax.Redirect, b Builtin, args []string, assigns []assignment) error {
	if err := s.assignAll(assigns); err != nil {
		return err
	}
	if args[0] == "exec" && len(args) == 1 {
		return s.keepRedirs(redirs)
	}
	undo, err := s.redirect(redirs)
	if err != nil {
		return s.redirFailed(err, true)
	}
	defer undo()
	return s.callBuiltin(b, args)
}

// withRedirs performs redirections around run; failing ones fail the
// command with status 1 and it does not run.
func (s *Shell) withRedirs(redirs []*syntax.Redirect, run func() error) error {
	undo, err := s.redirect(redirs)
	if err != nil {
		return s.redirFailed(err, false)
	}
	defer undo()
	return run()
}

// withTempAssigns makes prefix assignments visible (and exported) for the
// duration of run only.
func (s *Shell) withTempAssigns(assigns []assignment, run func() error) error {
	if len(assigns) == 0 {
		return run()
	}
	for _, a := range assigns {
		if x := s.vars.lookup(a.name); x != nil && x.readonly {
			s.errorf(msgNamed, a.name, errReadonly)
			return s.fatal(1)
		}
	}
	s.vars.pushFrame()
	defer s.vars.popFrame()
	for _, a := range assigns {
		x, _ := s.vars.shadow(a.name)
		x.value, x.set, x.exported = a.value, true, true
	}
	return run()
}

// callBuiltin runs a built-in with descriptors 1 and 2 as its output.
func (s *Shell) callBuiltin(b Builtin, args []string) error {
	out, errOut := s.fds.writer(1), s.fds.writer(2)
	if fb, ok := b.(flowBuiltin); ok {
		code, err := fb.Flow(s, args, out, errOut)
		s.status = code
		return err
	}
	s.status = b.Run(s, args, out, errOut)
	return nil
}

// callFunction runs a function with its arguments as the positional
// parameters, in a scope for its locals; return ends it.
func (s *Shell) callFunction(fn *syntax.FuncDecl, args []string) error {
	if err := s.enter(); err != nil {
		return err
	}
	saved := s.params
	s.params = args[1:]
	s.funcDepth++
	s.vars.pushFrame()
	defer func() {
		s.vars.popFrame()
		s.funcDepth--
		s.params = saved
		s.depth--
	}()
	err := s.runCompound(fn.Body)
	var ret *returnError
	if errors.As(err, &ret) {
		s.status = ret.code
		return nil
	}
	return err
}

// enter counts one level of nesting (call, eval, `.`) and refuses past the limit.
func (s *Shell) enter() error {
	if s.depth+1 > s.limits.MaxDepth {
		s.errorf("%s", errTooDeep)
		return s.fatal(1)
	}
	s.depth++
	return nil
}

// runExternal runs a program found on PATH (or named by path).
func (s *Shell) runExternal(args []string, assigns []assignment) error {
	path, status := s.findCommand(args[0])
	if status != 0 {
		s.status = status
		return nil
	}
	p, err := s.procs.Start(s.procSpec(path, args, assigns))
	if errors.Is(err, syscall.ENOEXEC) {
		return s.runScriptFile(path, args, assigns)
	}
	if err != nil {
		s.errorf(msgNamed, args[0], errText(err))
		s.status = 126
		return nil
	}
	if s.onStart != nil {
		s.onStart(p.Pid())
		s.onStart = nil
	}
	s.status = p.Wait()
	return nil
}

// procSpec is how a program is started: the exported variables plus the
// command's prefix assignments, the shell's directory and descriptors.
func (s *Shell) procSpec(path string, args []string, assigns []assignment) port.ProcSpec {
	env := s.vars.environ()
	for _, a := range assigns {
		env = append(env, a.name+"="+a.value)
	}
	return port.ProcSpec{
		Path: path, Args: args, Env: env, Dir: s.dir, Ctx: s.ctx,
		Stdin: s.fds.procIn(), Stdout: s.fds.procOut(1), Stderr: s.fds.procOut(2),
	}
}

// runScriptFile runs an executable without a #! line as a shell script, as
// POSIX asks: in a subshell, with the arguments as positional parameters.
func (s *Shell) runScriptFile(path string, args []string, assigns []assignment) error {
	src, err := s.fs.ReadFile(path)
	if err != nil {
		s.errorf(msgNamed, args[0], errText(err))
		s.status = 126
		return nil
	}
	sub, err := s.forkSubshell()
	if err != nil {
		return err
	}
	sub.arg0, sub.params, sub.funcs = args[0], args[1:], map[string]*syntax.FuncDecl{}
	for _, a := range assigns {
		_ = sub.vars.set(a.name, a.value, true)
	}
	sub.runAsChild(func() error { return sub.execSource(string(src)) })
	s.status = sub.status
	return nil
}

// redirFailed settles a failed redirection: a fatal expansion error stays
// fatal; otherwise the command fails with status 1, which ends a script
// when the command was a special built-in.
func (s *Shell) redirFailed(err error, special bool) error {
	if isFlow(err) {
		return err
	}
	if special {
		return s.fatal(1)
	}
	s.status = 1
	return nil
}

// keepRedirs is `exec` with only redirections: they stay in force for the
// rest of the shell.
func (s *Shell) keepRedirs(redirs []*syntax.Redirect) error {
	if _, err := s.redirect(redirs); err != nil {
		return s.redirFailed(err, true)
	}
	s.status = 0
	return nil
}

// isBuiltin is whether name runs as a built-in here, as `type` reports it.
func (s *Shell) isBuiltin(name string) bool {
	_, ok := s.builtinFor(name)
	return ok
}
