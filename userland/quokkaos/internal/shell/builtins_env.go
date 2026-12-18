package shell

import (
	"fmt"
	"io"
	"os"
	"sort"
	"strconv"
	"syscall"
	"time"
)

type envCmd struct{}

func (envCmd) Help() string { return "env                 print the environment" }
func (envCmd) Run(s *Shell, _ []string, out, _ io.Writer) int {
	for _, kv := range s.vars.environ() {
		_, _ = fmt.Fprintln(out, kv)
	}
	return 0
}

type helpCmd struct{}

func (helpCmd) Help() string { return "help                list the built-in commands" }
func (helpCmd) Run(s *Shell, _ []string, out, _ io.Writer) int {
	names := make([]string, 0, len(s.builtins))
	for n := range s.builtins {
		names = append(names, n)
	}
	sort.Strings(names)
	for _, n := range names {
		_, _ = fmt.Fprintln(out, s.builtins[n].Help())
	}
	_, _ = fmt.Fprintln(out, "Anything else runs as a program from PATH. This is a POSIX shell: see docs/shell.md.")
	return 0
}

type trueCmd struct{}

func (trueCmd) Help() string                                   { return "true                succeed" }
func (trueCmd) Run(*Shell, []string, io.Writer, io.Writer) int { return 0 }

type falseCmd struct{}

func (falseCmd) Help() string                                   { return "false               fail" }
func (falseCmd) Run(*Shell, []string, io.Writer, io.Writer) int { return 1 }

type whichCmd struct{}

func (whichCmd) Help() string { return "which name…         where a command comes from" }
func (whichCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	status := 0
	for _, n := range args[1:] {
		if _, ok := s.builtins[n]; ok {
			_, _ = fmt.Fprintf(out, "%s: shell built-in\n", n)
			continue
		}
		if p, ok := s.searchPath(n); ok {
			_, _ = fmt.Fprintln(out, p)
			continue
		}
		status = 1
	}
	return status
}

type sleepCmd struct{}

func (sleepCmd) Help() string { return "sleep seconds       wait" }
func (sleepCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	if len(args) != 2 {
		return s.fail(errOut, "sleep", fmt.Errorf("usage: sleep seconds"))
	}
	secs, err := strconv.ParseFloat(args[1], 64)
	if err != nil || secs < 0 {
		return s.fail(errOut, "sleep", fmt.Errorf("bad duration %q", args[1]))
	}
	select {
	case <-time.After(time.Duration(secs * float64(time.Second))):
		return 0
	case <-s.ctx.Done():
		return s.killedStatus()
	}
}

type unameCmd struct{}

func (unameCmd) Help() string { return "uname               the system's name, release and machine" }
func (unameCmd) Run(s *Shell, _ []string, out, errOut io.Writer) int {
	var u syscall.Utsname
	if err := syscall.Uname(&u); err != nil {
		return s.fail(errOut, "uname", err)
	}
	host, _ := os.Hostname()
	_, _ = fmt.Fprintf(out, "%s %s %s %s\n", utsString(u.Sysname[:]), host, utsString(u.Release[:]), utsString(u.Machine[:]))
	return 0
}

// utsString is a NUL-terminated utsname field as text.
func utsString[T int8 | uint8](field []T) string {
	b := make([]byte, 0, len(field))
	for _, c := range field {
		if c == 0 {
			break
		}
		b = append(b, byte(c))
	}
	return string(b)
}
