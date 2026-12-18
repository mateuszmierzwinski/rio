package shell

import (
	"strconv"
	"strings"
)

// specialParam is one special parameter's value.
type specialParam interface {
	value(s *Shell) (string, bool)
}

// specialParamTable is every special parameter but $0 and the positional ones.
var specialParamTable = map[string]specialParam{
	"#": countParam{}, "?": statusParam{}, "$": pidParam{}, "!": lastBgParam{},
	"-": flagsParam{}, "@": allParam{}, "*": allParam{}, "LINENO": linenoParam{},
}

type (
	countParam  struct{}
	statusParam struct{}
	pidParam    struct{}
	lastBgParam struct{}
	flagsParam  struct{}
	allParam    struct{}
	linenoParam struct{}
)

func (countParam) value(s *Shell) (string, bool)  { return strconv.Itoa(len(s.params)), true }
func (statusParam) value(s *Shell) (string, bool) { return strconv.Itoa(s.status), true }

// value of $$ is the shell's process id — the same in every subshell.
func (pidParam) value(s *Shell) (string, bool) { return strconv.Itoa(s.run.pid), true }

// value of $! is the last background job's process id; unset before one.
func (lastBgParam) value(s *Shell) (string, bool) {
	if s.lastBg == 0 {
		return "", false
	}
	return strconv.Itoa(s.lastBg), true
}

// value of $- is the set options' letters.
func (flagsParam) value(s *Shell) (string, bool) { return s.optionLetters(), true }

// value of $@ and $* outside their own rules (${@:-x}, ${#*}) is the
// parameters joined by spaces; set when there is at least one.
func (allParam) value(s *Shell) (string, bool) {
	return strings.Join(s.params, " "), len(s.params) > 0
}

// value of LINENO is the line of the command being run.
func (linenoParam) value(s *Shell) (string, bool) { return strconv.Itoa(s.line), true }
