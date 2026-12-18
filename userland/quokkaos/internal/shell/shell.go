package shell

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"io"
	"os"
	"strings"
	"sync/atomic"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// Shell is one interpreter. It is used by one goroutine; subshells,
// pipeline elements and background jobs each get a copy of their own.
type Shell struct {
	vars        *varStore
	funcs       map[string]*syntax.FuncDecl
	params      []string
	arg0        string
	opts        options
	dir         string
	status      int
	fds         fdTable
	jobs        *jobTable
	traps       *trapTable
	builtins    map[string]Builtin
	procs       port.ProcessRunner
	fs          port.FileSystem
	signals     port.SignalSource
	limits      Limits
	run         *runState
	ctx         context.Context
	cancel      context.CancelFunc
	depth       int // nesting: calls, eval, `.`, substitutions, subshells
	funcDepth   int
	dotDepth    int
	loopDepth   int
	noErrexit   int // >0 where set -e does not apply
	line        int
	interactive bool
	subshell    bool
	exiting     bool
	umask       uint32
	lastBg      int
	substStatus int // status of the last command substitution, -1 when none ran
	getopts     getoptsState
	onStart     func(pid int)
	killCode    *atomic.Int32 // status to end with once cancelled
	term        port.Terminal // the interactive terminal, nil when there is none
	// jobBase is the shell's own context while a command line runs under
	// one ^C can cancel: background jobs derive from it, so neither ^C
	// nor the line ending stops them. nil outside the edit loop.
	jobBase context.Context
}

// New returns a shell configured by cfg. The ports must be set.
func New(cfg Config) *Shell {
	s := &Shell{
		vars: newVarStore(cfg.Environ), funcs: map[string]*syntax.FuncDecl{}, params: cfg.Args,
		arg0: cfg.Name, dir: cfg.Dir, builtins: cfg.Builtins, procs: cfg.Procs, fs: cfg.FS,
		signals: cfg.Signals, limits: withDefaults(cfg.Limits), interactive: cfg.Interactive,
		jobs: newJobTable(), traps: newTrapTable(), umask: 0o022, substStatus: -1, opts: options{},
		term: cfg.Terminal,
	}
	if s.arg0 == "" {
		s.arg0 = "sh"
	}
	if s.builtins == nil {
		s.builtins = builtinTable()
	}
	s.run = &runState{pid: s.procs.Pid()}
	s.ctx, s.cancel = context.WithCancel(context.Background())
	s.killCode = new(atomic.Int32)
	s.fds[0] = readerEntry(cfg.Stdin)
	s.initVars()
	return s
}

// withDefaults fills the zero fields of l from DefaultLimits.
func withDefaults(l Limits) Limits {
	if l.MaxDepth <= 0 {
		l.MaxDepth = DefaultLimits.MaxDepth
	}
	if l.MaxValue <= 0 {
		l.MaxValue = DefaultLimits.MaxValue
	}
	if l.MaxFields <= 0 {
		l.MaxFields = DefaultLimits.MaxFields
	}
	return l
}

// initVars sets the variables a shell starts with.
func (s *Shell) initVars() {
	if v, _ := s.vars.get("PATH"); v == "" {
		_ = s.vars.set("PATH", "/bin:/sbin:/usr/bin", true)
	}
	_ = s.vars.set("PWD", s.dir, false)
	_ = s.vars.set("IFS", " \t\n", false)
	_ = s.vars.set("OPTIND", "1", false)
	_ = s.vars.set("PS2", "> ", false)
	_ = s.vars.set("PS4", "+ ", false)
}

// Exiting is true once the shell has been told to end (exit, a fatal error).
func (s *Shell) Exiting() bool { return s.exiting }

// Status is the last command's exit status.
func (s *Shell) Status() int { return s.status }

// RunLine runs a command string (sh -c, or one line typed) and returns the
// last status. It is RunScript under its historical name.
func (s *Shell) RunLine(src string, out, errOut io.Writer) int {
	return s.RunScript(src, out, errOut)
}

// RunScript runs source text, one complete command at a time, so a syntax
// error stops the script where it is and not before it starts.
func (s *Shell) RunScript(src string, out, errOut io.Writer) int {
	s.setOutput(out, errOut)
	s.runSource(src)
	return s.status
}

// Finish ends the shell: runs the EXIT trap and returns the final status.
func (s *Shell) Finish() int {
	s.runExitTrap()
	return s.status
}

// setOutput makes out and errOut descriptors 1 and 2.
func (s *Shell) setOutput(out, errOut io.Writer) {
	s.fds[1], s.fds[2] = writerEntry(out), writerEntry(errOut)
}

// runSource runs src as the shell's input: exit, or a syntax error in a
// script, ends the shell.
func (s *Shell) runSource(src string) {
	s.handleTop(s.execSource(src))
}

// printWarnings prints the parser's warnings after the first done and
// returns how many there are now.
func (s *Shell) printWarnings(p *syntax.Parser, done int) int {
	for _, w := range p.Warnings()[done:] {
		_, _ = fmt.Fprintf(s.fds.writer(2), "%s: %s\n", s.arg0, w)
	}
	return len(p.Warnings())
}

// syntaxError reports a parse error the way bash does, and sets status 2;
// a script ends there.
func (s *Shell) syntaxError(err error, interactive bool) {
	s.syntaxErrorIn(err, interactive, sourceOrigin{})
}

// syntaxErrorIn reports a parse error in source that came from somewhere:
// inside eval, bash names it and counts lines from the eval's own start.
func (s *Shell) syntaxErrorIn(err error, interactive bool, from sourceOrigin) {
	var se *syntax.Error
	if !errors.As(err, &se) {
		se = &syntax.Error{Line: s.line, Msg: err.Error()}
	}
	s.line = se.Line
	msg := se.Msg
	if from.name != "" {
		msg = fmt.Sprintf("%s: line %d: %s", from.name, se.Line-from.line+1, se.Msg)
	}
	s.errorfNoLine(msg, from.name != "")
	if se.Source != "" && !interactive {
		s.errorfNoLine("`"+se.Source+"'", from.name != "")
	}
	s.status = 2
}

// errorfNoLine prints msg as errorf does, or with only the $0 prefix when
// the message already carries its own line.
func (s *Shell) errorfNoLine(msg string, ownLine bool) {
	if !ownLine {
		s.errorf("%s", msg)
		return
	}
	_, _ = fmt.Fprintf(s.fds.writer(2), "%s: %s\n", s.arg0, msg)
}

// handleTop settles how a top-level statement ended: exit ends the shell, an
// abandoned line is just over, break/continue/return outside their context
// are spent.
func (s *Shell) handleTop(err error) {
	var ex *exitError
	if errors.As(err, &ex) {
		s.status = ex.code
		s.exiting = true
	}
}

// Loop reads commands from in and runs them until end of input or exit,
// reading more lines while a command is incomplete. With prompt set it
// prints PS1 (or the directory prompt) and PS2.
func (s *Shell) Loop(in io.Reader, out, errOut io.Writer, prompt bool) int {
	if s.term != nil && prompt {
		return s.editLoop(in, out, errOut)
	}
	s.setOutput(out, errOut)
	r := bufio.NewReader(in)
	var buf strings.Builder
	for !s.exiting {
		s.prompt(out, prompt, buf.Len() > 0)
		line, err := r.ReadString('\n')
		buf.WriteString(line)
		if err == nil && s.incomplete(buf.String()) {
			continue
		}
		if buf.Len() > 0 {
			s.runSource(buf.String())
			buf.Reset()
		}
		if err != nil {
			break
		}
	}
	return s.Finish()
}

// prompt prints PS1, or PS2 while a command is being continued.
func (s *Shell) prompt(out io.Writer, enabled, continued bool) {
	if !enabled {
		return
	}
	_, _ = fmt.Fprint(out, s.promptText(continued))
}

// promptText is PS1, or PS2 while a command is being continued.
func (s *Shell) promptText(continued bool) string {
	if continued {
		ps2, _ := s.vars.get("PS2")
		return ps2
	}
	return s.Prompt()
}

// incomplete reports whether src stops in the middle of a command.
func (s *Shell) incomplete(src string) bool {
	if endsInContinuation(src) {
		return true
	}
	_, err := syntax.Parse(src, syntax.Config{Interactive: true, MaxDepth: s.limits.MaxDepth})
	var se *syntax.Error
	return errors.As(err, &se) && se.Incomplete
}

// Prompt is the interactive prompt: PS1 when set, otherwise the directory
// and # or $.
func (s *Shell) Prompt() string {
	if ps1, ok := s.vars.get("PS1"); ok {
		return ps1
	}
	mark := "$"
	if os.Geteuid() == 0 {
		mark = "#"
	}
	return s.dir + " " + mark + " "
}

// errorf prints an error as bash does: "$0: line N: message" in a script,
// "$0: message" interactively.
func (s *Shell) errorf(format string, args ...any) {
	prefix := s.arg0 + ": "
	if !s.interactive {
		prefix += fmt.Sprintf("line %d: ", s.line)
	}
	_, _ = fmt.Fprintf(s.fds.writer(2), "%s%s\n", prefix, fmt.Sprintf(format, args...))
}

// fail prints a built-in's error ("name: problem") and returns status 1.
func (s *Shell) fail(_ io.Writer, name string, err error) int {
	s.errorf(msgNamed, name, errText(err))
	return 1
}

// fatal is the flow after an error that ends a script: exit with code, or
// in an interactive shell abandon the command line.
func (s *Shell) fatal(code int) error {
	s.status = code
	if s.interactive && !s.subshell {
		return errAbort
	}
	return &exitError{code: code}
}

// abs resolves a path against the working directory.
func (s *Shell) abs(p string) string { return absPath(s.dir, p) }

// stdin is descriptor 0 as a reader (empty when closed).
func (s *Shell) stdin() io.Reader { return s.fds.reader(0) }

// SetOptions turns on `set` options by letter ("ex" is set -e -x), for
// the command line's -e, -u and -x. An unknown letter is ignored.
func (s *Shell) SetOptions(letters string) {
	for i := 0; i < len(letters); i++ {
		if isOptionLetter(letters[i]) {
			s.opts[letters[i]] = true
		}
	}
}
