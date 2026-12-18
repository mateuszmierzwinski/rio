package shell

import (
	"context"
	"errors"
	"io"
	"os"
	"strings"
	"sync/atomic"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/lineedit"
)

// interruptStatus is the status of a command line ^C abandoned: 128 + SIGINT.
const interruptStatus = 130

// editLoop is Loop on a terminal: lines come from the line editor, with
// history and TAB completion, and ^C abandons the line being typed or the
// command running — never the shell. The terminal is raw only while a line
// is typed and given back as the shell found it at the end.
func (s *Shell) editLoop(in io.Reader, out, errOut io.Writer) int {
	s.setOutput(out, errOut)
	ed := lineedit.New(in, out, shellCompleter{s: s}, s.term.Columns)
	intr := s.catchInterrupts()
	defer func() { _ = s.term.Restore() }()
	var buf strings.Builder
	for !s.exiting {
		line, err := s.readEdited(ed, buf.Len() > 0)
		if errors.Is(err, lineedit.ErrInterrupted) {
			buf.Reset()
			s.status = interruptStatus
			continue
		}
		if err != nil {
			break
		}
		buf.WriteString(line + "\n")
		if s.incomplete(buf.String()) {
			continue
		}
		ed.AddHistory(strings.TrimSuffix(buf.String(), "\n"))
		s.runInterruptibly(buf.String(), intr)
		buf.Reset()
	}
	return s.Finish()
}

// readEdited reads one line with the terminal raw, and puts it back in
// line mode for whatever runs next.
func (s *Shell) readEdited(ed *lineedit.Editor, continued bool) (string, error) {
	_ = s.term.Raw()
	defer func() { _ = s.term.Cooked() }()
	return ed.ReadLine(s.promptText(continued))
}

// catchInterrupts takes SIGINT and SIGQUIT from the default action, which
// would end the shell. Caught — not ignored — so a command the shell starts
// gets them back at its exec and ^C still stops it.
func (s *Shell) catchInterrupts() <-chan os.Signal {
	intr := make(chan os.Signal, 1) // signal.Notify never blocks: one pending is enough
	s.signals.Notify(intr, syscall.SIGINT, syscall.SIGQUIT)
	return intr
}

// runInterruptibly runs one command line under a context ^C cancels. The
// watcher goroutine ends when the line does (done) or after cancelling it;
// the line's context is cancelled either way so nothing it made outlives it.
func (s *Shell) runInterruptibly(src string, intr <-chan os.Signal) {
	drain(intr)
	base, baseCancel, baseCode := s.ctx, s.cancel, s.killCode
	ctx, cancel := context.WithCancel(base)
	code := new(atomic.Int32)
	s.ctx, s.cancel, s.killCode, s.jobBase = ctx, cancel, code, base
	done := make(chan struct{})
	var interrupted atomic.Bool
	go watchInterrupt(intr, done, func() {
		interrupted.Store(true)
		code.CompareAndSwap(0, interruptStatus)
		cancel()
	})
	s.runSource(src)
	close(done)
	cancel()
	s.ctx, s.cancel, s.killCode, s.jobBase = base, baseCancel, baseCode, nil
	if interrupted.Load() {
		s.exiting = false
		s.status = interruptStatus
		_, _ = io.WriteString(s.fds.writer(2), "\n")
	}
}

// watchInterrupt calls stop on the first signal from intr, or returns
// when done closes.
func watchInterrupt(intr <-chan os.Signal, done <-chan struct{}, stop func()) {
	select {
	case <-intr:
		stop()
	case <-done:
	}
}

// drain discards signals that arrived while no command was running.
func drain(intr <-chan os.Signal) {
	for {
		select {
		case <-intr:
		default:
			return
		}
	}
}
