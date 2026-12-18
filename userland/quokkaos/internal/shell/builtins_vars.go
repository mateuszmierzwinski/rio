package shell

import (
	"fmt"
	"io"
	"slices"
	"strconv"
	"strings"
)

// varAttr is an attribute export and readonly put on variables.
type varAttr struct {
	cmd  string
	has  func(*variable) bool
	mark func(*variable)
}

var (
	exportAttr = varAttr{
		cmd: "export", has: func(x *variable) bool { return x.exported }, mark: func(x *variable) { x.exported = true },
	}
	readonlyAttr = varAttr{
		cmd: "readonly", has: func(x *variable) bool { return x.readonly }, mark: func(x *variable) { x.readonly = true },
	}
)

type exportCmd struct{}

func (exportCmd) Help() string { return "export [-p] name[=value]…  export variables to programs" }

// Flow exports; an invalid name or a readonly variable ends a script.
func (exportCmd) Flow(s *Shell, args []string, out, _ io.Writer) (int, error) {
	return s.declareFlow(args, out, exportAttr)
}

type readonlyCmd struct{}

func (readonlyCmd) Help() string { return "readonly [-p] name[=value]…  make variables unchangeable" }

// Flow marks readonly; an invalid name or a readonly variable ends a script.
func (readonlyCmd) Flow(s *Shell, args []string, out, _ io.Writer) (int, error) {
	return s.declareFlow(args, out, readonlyAttr)
}

// declareFlow is declareVars for a special built-in: an error is fatal.
func (s *Shell) declareFlow(args []string, out io.Writer, attr varAttr) (int, error) {
	if code := s.declareVars(args, out, attr); code != 0 {
		return code, s.fatal(code)
	}
	return 0, nil
}

// declareVars is export and readonly: assign the name=value arguments and
// put the attribute on every name; with none (or -p), list the variables
// that have it, in a form the shell can read back.
func (s *Shell) declareVars(args []string, out io.Writer, attr varAttr) int {
	names := args[1:]
	if len(names) > 0 && names[0] == "-p" {
		names = names[1:]
	}
	if len(names) == 0 {
		s.printDeclared(out, attr)
		return 0
	}
	status := 0
	for _, arg := range names {
		if !s.declareOne(arg, attr) {
			status = 1
		}
	}
	return status
}

// declareOne handles one name or name=value of export/readonly.
func (s *Shell) declareOne(arg string, attr varAttr) bool {
	name, value, hasValue := strings.Cut(arg, "=")
	if !isName(name) {
		s.errorf("%s: `%s': %s", attr.cmd, arg, errNotIdentifier)
		return false
	}
	if hasValue {
		if err := s.setVar(name, value); err != nil {
			s.errorf(msgNamed, name, err)
			return false
		}
	}
	attr.mark(s.vars.declare(name))
	return true
}

// printDeclared lists the variables with an attribute: `export NAME="v"`.
func (s *Shell) printDeclared(out io.Writer, attr varAttr) {
	for _, name := range s.vars.names() {
		x := s.vars.lookup(name)
		if !attr.has(x) {
			continue
		}
		if x.set {
			_, _ = fmt.Fprintf(out, "%s %s=%s\n", attr.cmd, name, doubleQuote(x.value))
		} else {
			_, _ = fmt.Fprintf(out, "%s %s\n", attr.cmd, name)
		}
	}
}

type unsetCmd struct{}

func (unsetCmd) Help() string { return "unset [-v|-f] name…  remove variables (or functions)" }

// Flow removes variables or, with -f, functions. Unsetting a readonly
// variable ends a script, as for any special built-in's error.
func (unsetCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	names, funcs := args[1:], false
	for len(names) > 0 && (names[0] == "-f" || names[0] == "-v") {
		funcs, names = names[0] == "-f", names[1:]
	}
	for _, name := range names {
		if funcs {
			delete(s.funcs, name)
			continue
		}
		if err := s.vars.unset(name); err != nil {
			s.errorf("unset: %s: cannot unset: %s", name, err)
			return 1, s.fatal(1)
		}
	}
	return 0, nil
}

type localCmd struct{}

func (localCmd) Help() string {
	return "local name[=value]…  variables visible only in this function call"
}
func (localCmd) Run(s *Shell, args []string, _, _ io.Writer) int {
	if s.funcDepth == 0 {
		s.errorf("local: can only be used in a function")
		return 1
	}
	status := 0
	for _, arg := range args[1:] {
		if !s.localOne(arg) {
			status = 1
		}
	}
	return status
}

// localOne declares one local, with its value when given.
func (s *Shell) localOne(arg string) bool {
	name, value, hasValue := strings.Cut(arg, "=")
	if !isName(name) {
		s.errorf("local: `%s': %s", arg, errNotIdentifier)
		return false
	}
	if x := s.vars.lookup(name); x != nil && x.readonly {
		s.errorf("local: %s: %s", name, errReadonly)
		return false
	}
	x, _ := s.vars.shadow(name)
	if hasValue {
		x.value, x.set = value, true
	}
	return true
}

type shiftCmd struct{}

func (shiftCmd) Help() string { return "shift [n]           drop the first n positional parameters" }

// Flow drops parameters; a count that is not a number ends a script, one
// larger than $# only fails.
func (shiftCmd) Flow(s *Shell, args []string, _, _ io.Writer) (int, error) {
	n := 1
	if len(args) > 1 {
		v, err := strconv.Atoi(args[1])
		if err != nil || v < 0 {
			s.errorf("shift: %s: numeric argument required", args[1])
			return 2, s.fatal(2)
		}
		n = v
	}
	if n > len(s.params) {
		s.errorf("shift: %d: shift count out of range", n)
		return 1, nil
	}
	s.params = s.params[n:]
	return 0, nil
}

type setCmd struct{}

func (setCmd) Help() string {
	return "set [-euxfaCvn] [-o name] [--] [args…]  options and positional parameters"
}
func (setCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	if len(args) == 1 {
		s.printVars(out)
		return 0
	}
	i, status := s.setOptions(args, out)
	if status != 0 {
		return status
	}
	if i < len(args) || i > 1 && args[i-1] == "--" {
		s.params = slices.Clone(args[i:])
	}
	return 0
}

// setOptions applies the option arguments of set and returns the index of
// the first positional argument.
func (s *Shell) setOptions(args []string, out io.Writer) (int, int) {
	i := 1
	for ; i < len(args); i++ {
		a := args[i]
		switch {
		case a == "--":
			return i + 1, 0
		case a == "-":
			s.opts[optXtrace], s.opts[optVerbose] = false, false
			return i + 1, 0
		case len(a) < 2 || a[0] != '-' && a[0] != '+':
			return i, 0
		case a[1:] == "o":
			var status int
			i, status = s.setNamedOption(args, i, a[0] == '-', out)
			if status != 0 {
				return i, status
			}
		default:
			if status := s.setLetters(a); status != 0 {
				return i, status
			}
		}
	}
	return i, 0
}

// setLetters applies -abc / +abc.
func (s *Shell) setLetters(a string) int {
	for j := 1; j < len(a); j++ {
		if !isOptionLetter(a[j]) {
			s.errorf("set: %c%c: invalid option", a[0], a[j])
			return 2
		}
		s.opts[a[j]] = a[0] == '-'
	}
	return 0
}

// setNamedOption applies -o name / +o name; with no name it lists them.
func (s *Shell) setNamedOption(args []string, i int, on bool, out io.Writer) (int, int) {
	if i+1 >= len(args) {
		s.printOptions(out, on)
		return i, 0
	}
	letter, ok := optionNames[args[i+1]]
	if !ok {
		s.errorf("set: %s: invalid option name", args[i+1])
		return i + 1, 2
	}
	s.opts[letter] = on
	return i + 1, 0
}

// printOptions is `set -o` (a table) or `set +o` (commands).
func (s *Shell) printOptions(out io.Writer, table bool) {
	names := make([]string, 0, len(optionNames))
	for name := range optionNames {
		names = append(names, name)
	}
	slices.Sort(names)
	for _, name := range names {
		on := s.opts[optionNames[name]]
		if table {
			_, _ = fmt.Fprintf(out, "%-15s\t%s\n", name, onOff(on))
		} else {
			_, _ = fmt.Fprintf(out, "set %co %s\n", optionSign(on), name)
		}
	}
}

// printVars is `set` alone: every variable, quoted to be read back.
func (s *Shell) printVars(out io.Writer) {
	for _, name := range s.vars.names() {
		if v, ok := s.vars.get(name); ok {
			_, _ = fmt.Fprintf(out, "%s=%s\n", name, singleQuote(v))
		}
	}
}

// isOptionLetter reports whether c is an option set knows.
func isOptionLetter(c byte) bool {
	for _, letter := range optionNames {
		if letter == c {
			return true
		}
	}
	return false
}
