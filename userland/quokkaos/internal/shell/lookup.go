package shell

import (
	"fmt"
	"sort"
	"strings"
)

// findCommand resolves a program name to a path. When it cannot, it reports
// why as bash does and returns 127 (not found) or 126 (not runnable).
func (s *Shell) findCommand(name string) (string, int) {
	if strings.Contains(name, "/") {
		return s.checkProgram(name, s.abs(name))
	}
	if p, ok := s.searchPath(name); ok {
		return p, 0
	}
	s.errorf("%s: command not found", name)
	return "", 127
}

// checkProgram checks that a path names a runnable file.
func (s *Shell) checkProgram(name, p string) (string, int) {
	fi, err := s.fs.Stat(p)
	switch {
	case err != nil:
		s.errorf(msgNamed, name, errText(err))
		return "", 127
	case fi.IsDir():
		s.errorf("%s: Is a directory", name)
		return "", 126
	case !s.fs.Access(p, 1):
		s.errorf("%s: Permission denied", name)
		return "", 126
	}
	return p, 0
}

// searchPath finds an executable file on PATH (an empty entry is the
// working directory).
func (s *Shell) searchPath(name string) (string, bool) {
	path, _ := s.vars.get("PATH")
	for _, dir := range strings.Split(path, ":") {
		if dir == "" {
			dir = "."
		}
		p := s.abs(dir + "/" + name)
		if fi, err := s.fs.Stat(p); err == nil && !fi.IsDir() && s.fs.Access(p, 1) {
			return p, true
		}
	}
	return "", false
}

// trace prints a command under set -x: PS4, then its assignments and words,
// quoted so they could be typed back.
func (s *Shell) trace(assigns []assignment, args []string) {
	if !s.opts[optXtrace] {
		return
	}
	ps4, _ := s.vars.get("PS4")
	w := s.fds.writer(2)
	for _, a := range assigns {
		_, _ = fmt.Fprintf(w, "%s%s=%s\n", ps4, a.name, traceQuote(a.value))
	}
	if len(args) == 0 {
		return
	}
	quoted := make([]string, len(args))
	for i, a := range args {
		quoted[i] = traceQuote(a)
	}
	_, _ = fmt.Fprintf(w, "%s%s\n", ps4, strings.Join(quoted, " "))
}

// optionLetters is $-: the letters of the options that are on, sorted.
func (s *Shell) optionLetters() string {
	var letters []string
	for letter, on := range s.opts {
		if on {
			letters = append(letters, string(letter))
		}
	}
	sort.Strings(letters)
	return strings.Join(letters, "")
}
