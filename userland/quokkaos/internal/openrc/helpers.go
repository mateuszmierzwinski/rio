package openrc

import (
	"fmt"
	"io"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell"
)

// message is einfo and its kin: a line with a mark, to standard output or
// (eerror) standard error, silenced by EINFO_QUIET or, for the v… forms,
// shown only with EINFO_VERBOSE.
type message struct {
	mark    string
	toErr   bool
	verbose bool
	begin   bool // ebegin: ends with " ..."
}

func (m message) Help() string { return "einfo/ewarn/eerror/ebegin [message]  print a status line" }

// Run prints the message and returns 0 (eerror returns 1, as OpenRC's does).
func (m message) Run(s *shell.Shell, args []string, out, errOut io.Writer) int {
	if m.silent(s) {
		return 0
	}
	line := fmt.Sprintf(" %s %s", m.mark, strings.Join(args[1:], " "))
	if m.begin {
		line += " ..."
	}
	w := out
	if m.toErr {
		w = errOut
	}
	_, _ = fmt.Fprintln(w, line)
	return boolStatus(!m.toErr)
}

// silent reports whether this message is suppressed now.
func (m message) silent(s *shell.Shell) bool {
	quiet, _ := s.Var("EINFO_QUIET")
	verbose, _ := s.Var("EINFO_VERBOSE")
	return yes(quiet) && !m.toErr || m.verbose && !yes(verbose)
}

// endCmd is eend and ewend: the result of what ebegin began.
type endCmd struct {
	warn    bool
	verbose bool
}

func (e endCmd) Help() string {
	return "eend status [message]  print [ ok ] or [ !! ], and the message on failure"
}

// Run prints [ ok ] for status 0, otherwise the message (as eerror, or
// ewarn for ewend) and [ !! ]; it returns the status it was given.
func (e endCmd) Run(s *shell.Shell, args []string, out, errOut io.Writer) int {
	status := 0
	if len(args) > 1 {
		status, _ = strconv.Atoi(args[1])
	}
	if e.verbose {
		if v, _ := s.Var("EINFO_VERBOSE"); !yes(v) {
			return status
		}
	}
	if status != 0 && len(args) > 2 {
		failure := message{mark: "*", toErr: !e.warn}
		failure.Run(s, append([]string{"eend"}, args[2:]...), out, errOut)
	}
	if q, _ := s.Var("EINFO_QUIET"); !yes(q) {
		_, _ = fmt.Fprintln(out, resultMark(status))
	}
	return status
}

// yesnoCmd is yesno: whether a value — or the variable it names — means yes.
type yesnoCmd struct{}

func (yesnoCmd) Help() string {
	return "yesno value|name    true for yes/true/on/1, false for no/false/off/0"
}

// Run tests the value; one that is neither yes nor no is looked up as a
// variable name, and an unclear one is reported and false.
func (yesnoCmd) Run(s *shell.Shell, args []string, _, _ io.Writer) int {
	if len(args) < 2 || args[1] == "" {
		return 1
	}
	v := args[1]
	if yes(v) || no(v) {
		return boolStatus(yes(v))
	}
	if !ValidName(v) {
		return 1
	}
	if named, _ := s.Var(v); yes(named) || no(named) {
		return boolStatus(yes(named))
	}
	s.Errorf("$%s is not set properly", v)
	return 1
}

// boolStatus is 0 for true.
func boolStatus(ok bool) int {
	if ok {
		return 0
	}
	return 1
}

// resultMark is eend's verdict for a status.
func resultMark(status int) string {
	if status == 0 {
		return " [ ok ]"
	}
	return " [ !! ]"
}
