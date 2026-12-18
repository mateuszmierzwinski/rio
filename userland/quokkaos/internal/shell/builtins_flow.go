package shell

import (
	"errors"
	"io"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

type exitCmd struct{}

func (exitCmd) Help() string {
	return "exit [n]            leave the shell with status n (default: the last one)"
}

// Flow ends the shell; a status that is not a number is status 2.
func (exitCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	code := s.status
	if len(args) > 1 {
		n, err := strconv.Atoi(args[1])
		if err != nil {
			s.errorf("exit: %s: numeric argument required", args[1])
			n = 2
		}
		code = n & 0xff
	}
	return code, &exitError{code: code}
}

type returnCmd struct{}

func (returnCmd) Help() string { return "return [n]          leave a function or a sourced file" }

// Flow leaves the function or dot script; outside one it is an error that
// ends a script.
func (returnCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	if s.funcDepth == 0 && s.dotDepth == 0 {
		s.errorf("return: can only `return' from a function or sourced script")
		return 2, s.fatal(2)
	}
	code := s.status
	if len(args) > 1 {
		n, err := strconv.Atoi(args[1])
		if err != nil {
			s.errorf("return: %s: numeric argument required", args[1])
			n = 2
		}
		code = n & 0xff
	}
	return code, &returnError{code: code}
}

// loopCmd is break (brk) or continue.
type loopCmd struct{ brk bool }

func (l loopCmd) Help() string {
	if l.brk {
		return "break [n]           leave n enclosing loops"
	}
	return "continue [n]        start the next pass of the n-th enclosing loop"
}

// Flow unwinds to the n-th enclosing loop; outside any loop it does nothing.
func (l loopCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	n := 1
	if len(args) > 1 {
		v, err := strconv.Atoi(args[1])
		if err != nil || v < 1 {
			s.errorf("%s: %s: loop count out of range", args[0], args[1])
			return 1, nil
		}
		n = v
	}
	if s.loopDepth == 0 {
		return 0, nil
	}
	return 0, &loopError{n: min(n, s.loopDepth), brk: l.brk}
}

type evalCmd struct{}

func (evalCmd) Help() string {
	return "eval words…         run the words, joined by spaces, as shell input"
}

// Flow parses its arguments as a script and runs them in this shell.
func (evalCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	src := strings.Join(args[1:], " ")
	if strings.TrimSpace(src) == "" {
		return 0, nil
	}
	if err := s.enter(); err != nil {
		return 1, err
	}
	defer func() { s.depth-- }()
	s.status = 0
	err := s.execSourceFrom(src+"\n", sourceOrigin{name: "eval", line: s.line})
	return s.status, err
}

type dotCmd struct{}

func (dotCmd) Help() string {
	return ". file [args…]      run a file's commands in this shell (also: source)"
}

// Flow runs a file in this shell; return leaves it. With arguments, they
// are its positional parameters while it runs.
func (dotCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	if len(args) < 2 {
		s.errorf("%s: filename argument required", args[0])
		return 2, nil
	}
	src, err := s.readDotFile(args[1])
	if err != nil {
		s.errorf(msgNamed, args[1], errText(err))
		return 1, s.fatal(1)
	}
	if err := s.enter(); err != nil {
		return 1, err
	}
	saved := s.params
	if len(args) > 2 {
		s.params = args[2:]
	}
	s.dotDepth++
	defer func() { s.dotDepth--; s.depth--; s.params = saved }()
	return s.runDotSource(src)
}

// runDotSource runs a dot script's text; return ends it with its status.
func (s *Shell) runDotSource(src string) (int, error) {
	s.status = 0
	err := s.execSource(src)
	var ret *returnError
	if errors.As(err, &ret) {
		return ret.code, nil
	}
	return s.status, err
}

// readDotFile reads the file `.` names: as a path when it has a slash,
// otherwise the first readable file of that name on PATH.
func (s *Shell) readDotFile(name string) (string, error) {
	path := s.abs(name)
	if !strings.Contains(name, "/") {
		if p, ok := s.searchReadable(name); ok {
			path = p
		}
	}
	data, err := s.fs.ReadFile(path)
	return string(data), err
}

// searchReadable finds a readable regular file on PATH.
func (s *Shell) searchReadable(name string) (string, bool) {
	path, _ := s.vars.get("PATH")
	for _, dir := range strings.Split(path, ":") {
		p := s.abs(dirOrDot(dir) + "/" + name)
		if fi, err := s.fs.Stat(p); err == nil && fi.Mode().IsRegular() && s.fs.Access(p, 4) {
			return p, true
		}
	}
	return "", false
}

type execCmd struct{}

func (execCmd) Help() string {
	return "exec [cmd args…]    replace the shell with a program (alone: keep redirections)"
}

// Flow replaces the shell's process with a program; it returns only when
// that fails, which ends a script.
func (execCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	if len(args) < 2 {
		return 0, nil
	}
	path, status := s.findCommand(args[1])
	if status != 0 {
		return status, s.fatal(status)
	}
	err := s.procs.Exec(s.procSpec(path, args[1:], nil))
	s.errorf("exec: %s: %s", args[1], errText(err))
	return 126, s.fatal(126)
}

// execSource parses and runs source text in this shell, one complete
// command at a time, and returns the first flow that ends it. A syntax
// error is reported and ends a script with status 2.
func (s *Shell) execSource(src string) error { return s.execSourceFrom(src, sourceOrigin{}) }

// execSourceFrom is execSource for text that came from somewhere (eval):
// its lines are numbered from where it came from.
func (s *Shell) execSourceFrom(src string, from sourceOrigin) error {
	p := syntax.NewParser(src, syntax.Config{MaxDepth: s.limits.MaxDepth, Line: from.line})
	warned := 0
	for {
		stmts, err := p.Next()
		warned = s.printWarnings(p, warned)
		if err == io.EOF {
			return nil
		}
		if err != nil {
			s.syntaxErrorIn(err, s.interactive, from)
			return s.fatal(2)
		}
		if err := s.runStmts(stmts); err != nil {
			return err
		}
	}
}
