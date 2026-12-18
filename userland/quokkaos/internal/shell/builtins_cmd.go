package shell

import (
	"fmt"
	"io"
)

// reservedWords are the shell's keywords, for type and command -v.
var reservedWords = map[string]bool{
	"if": true, "then": true, "else": true, "elif": true, "fi": true, "do": true, "done": true,
	"case": true, "esac": true, "while": true, "until": true, "for": true, "in": true,
	"{": true, "}": true, "!": true,
}

type commandCmd struct{}

func (commandCmd) Help() string {
	return "command [-v|-V] name [args…]  run a command, skipping functions (-v: say what it is)"
}

// Flow runs a command bypassing functions (a special built-in run this way
// loses its special status), or with -v/-V describes names.
func (commandCmd) Flow(s *Shell, args []string, out, _ io.Writer) (int, error) {
	i, describe := 1, byte(0)
	for ; i < len(args); i++ {
		a := args[i]
		if a == "--" {
			i++
			break
		}
		if a != "-v" && a != "-V" && a != "-p" {
			break
		}
		if a != "-p" {
			describe = a[1]
		}
	}
	if i >= len(args) {
		return 0, nil
	}
	if describe != 0 {
		return s.describeAll(out, args[i:], describe == 'V', "command"), nil
	}
	err := s.dispatch(nil, args[i:], nil, true)
	return s.status, err
}

type typeCmd struct{}

func (typeCmd) Help() string { return "type name…          say what each name is" }
func (typeCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	return s.describeAll(out, args[1:], true, "type")
}

// describeAll describes names: verbose as type does, or as command -v (the
// name, or the program's path). Status 1 when one is not found.
func (s *Shell) describeAll(out io.Writer, names []string, verbose bool, cmd string) int {
	status := 0
	for _, name := range names {
		text, found := s.describe(name, verbose)
		if !found {
			if verbose {
				s.errorf("%s: %s: not found", cmd, name)
			}
			status = 1
			continue
		}
		_, _ = fmt.Fprintln(out, text)
	}
	return status
}

// describe says what a name runs as. A function's body is not printed
// (bash prints it re-indented; see docs/shell.md).
func (s *Shell) describe(name string, verbose bool) (string, bool) {
	kind := ""
	switch {
	case reservedWords[name]:
		kind = "a shell keyword"
	case s.funcs[name] != nil:
		kind = "a function"
	case specialBuiltins[name] && s.builtins[name] != nil:
		kind = "a special shell builtin"
	case s.isBuiltin(name):
		kind = "a shell builtin"
	default:
		return s.describeProgram(name, verbose)
	}
	if !verbose {
		return name, true
	}
	return name + " is " + kind, true
}

// describeProgram describes a program on PATH.
func (s *Shell) describeProgram(name string, verbose bool) (string, bool) {
	p, ok := s.searchPath(name)
	if !ok {
		return "", false
	}
	if verbose {
		return name + " is " + p, true
	}
	return p, true
}

type cdCmd struct{}

func (cdCmd) Help() string {
	return "cd [dir|-]          change directory (default $HOME; - is the previous one)"
}

// Run changes the working directory and keeps PWD and OLDPWD.
func (cdCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	operands := args[1:]
	for len(operands) > 0 && (operands[0] == "-L" || operands[0] == "-P") {
		operands = operands[1:]
	}
	target, ok := s.cdTarget(operands)
	if !ok {
		return 1
	}
	p := s.abs(target)
	if fi, err := s.fs.Stat(p); err != nil || !fi.IsDir() {
		s.errorf("cd: %s: %s", target, cdErrText(err))
		return 1
	}
	_ = s.vars.set("OLDPWD", s.dir, false)
	s.dir = p
	_ = s.vars.set("PWD", p, false)
	if len(operands) > 0 && operands[0] == "-" {
		_, _ = fmt.Fprintln(out, p)
	}
	return 0
}

// cdTarget is where cd goes: the operand, $HOME, or $OLDPWD for -.
func (s *Shell) cdTarget(operands []string) (string, bool) {
	name := "HOME"
	if len(operands) > 0 && operands[0] != "-" {
		return operands[0], true
	}
	if len(operands) > 0 {
		name = "OLDPWD"
	}
	v, ok := s.vars.get(name)
	if !ok || v == "" {
		s.errorf("cd: %s not set", name)
		return "", false
	}
	return v, true
}

// cdErrText is why cd could not go somewhere.
func cdErrText(err error) string {
	if err == nil {
		return "Not a directory"
	}
	return errText(err)
}

type pwdCmd struct{}

func (pwdCmd) Help() string { return "pwd                 print the working directory" }
func (pwdCmd) Run(s *Shell, _ []string, out, _ io.Writer) int {
	return s.writeOut(out, "pwd", s.dir+"\n")
}
