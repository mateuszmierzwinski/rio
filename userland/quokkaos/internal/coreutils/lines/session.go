package lines

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// newSession is one run of command name: its context, its streams and a
// buffered standard output.
func newSession(ctx context.Context, env *coreutils.Env, name string) *session {
	return &session{ctx: ctx, env: env, name: name, out: bufio.NewWriterSize(env.Stdout, bufSize)}
}

// each calls fn with every operand's contents in turn — standard input for
// "-" or for no operands — and reports one that cannot be opened or read as
// "name: file: reason", with the file name made safe to print. The status
// is 1 when any failed.
func (s *session) each(files []string, fn func(r io.Reader, file string) error) int {
	if len(files) == 0 {
		files = []string{coreutils.Stdin}
	}
	status := 0
	for _, f := range files {
		if err := s.withInput(f, fn); err != nil {
			status = s.reportFile(f, err)
		}
	}
	return status
}

// withInput opens one operand, hands it to fn through reader and closes it.
func (s *session) withInput(file string, fn func(r io.Reader, file string) error) error {
	if file == coreutils.Stdin {
		return fn(s.reader(s.env.Stdin), file)
	}
	r, err := s.env.FS.Open(file)
	if err != nil {
		return err
	}
	defer func() { _ = r.Close() }()
	return fn(s.reader(r), file)
}

// reader is r stopping at the session's end, and flushing what is pending
// before each read when flushOnRead is set: a read may wait (on a pipe or
// a terminal), and the reader at the other end of standard output must not
// wait with it.
func (s *session) reader(r io.Reader) io.Reader {
	pr := pollReader{ctx: s.ctx, r: r}
	if s.flushOnRead {
		pr.before = s.flush
	}
	return pr
}

// Read fails with the context's error once it has ended, and otherwise
// reads r after calling before.
func (p pollReader) Read(b []byte) (int, error) {
	if err := p.ctx.Err(); err != nil {
		return 0, err
	}
	if p.before != nil {
		p.before()
	}
	return p.r.Read(b)
}

// flush writes the session's buffer and then the binary's own one.
func (s *session) flush() {
	_ = s.out.Flush()
	coreutils.Flush(s.env)
}

// reportFile prints "name: file: reason" and returns status 1.
func (s *session) reportFile(file string, err error) int {
	return coreutils.ReportFile(s.env, s.name, file, err)
}

// report prints "name: reason" and returns status 1.
func (s *session) report(err error) int {
	return coreutils.Report(s.env, s.name, err)
}

// argStatus is the status for an argument error: 2 for a usage error
// (already printed), otherwise 1 with "name: reason".
func (s *session) argStatus(err error) int {
	if errors.Is(err, getopt.ErrUsage) {
		return 2
	}
	return s.report(err)
}

// finish flushes standard output and returns status, or 1 with "name:
// write error: reason" when the output could not be written.
func (s *session) finish(status int) int {
	if err := s.out.Flush(); err != nil {
		return s.report(fmt.Errorf("%w: %w", ErrWriteError, coreutils.CleanErr(err)))
	}
	return status
}

// isCanceled is whether err is the session's context ending, which stops a
// command quietly rather than being an error about a file.
func isCanceled(err error) bool {
	return errors.Is(err, context.Canceled) || errors.Is(err, context.DeadlineExceeded)
}
