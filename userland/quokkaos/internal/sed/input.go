package sed

import (
	"bufio"
	"errors"
	"io"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// inputStream is the lines of one or more files read as one stream, with
// one line read ahead so that $ can tell the last line.
type inputStream struct {
	env     *coreutils.Env
	files   []string
	idx     int
	sep     byte
	r       *bufio.Reader
	closer  io.Closer
	name    string
	pending *lineRec
	bad     bool // a file could not be opened: status 2, sed goes on
	fatal   bool // a read error: the stream ends there, status 4
}

// newInputStream is a stream over files, lines ending in sep.
func newInputStream(env *coreutils.Env, files []string, sep byte) *inputStream {
	return &inputStream{env: env, files: files, sep: sep}
}

// next is the next line; false at the end of the stream.
func (s *inputStream) next() (lineRec, bool) {
	if !s.fill() {
		return lineRec{}, false
	}
	rec := *s.pending
	s.pending = nil
	return rec, true
}

// isLast is whether no line follows the current one.
func (s *inputStream) isLast() bool { return !s.fill() }

// fill reads a line ahead, opening the next files as they run out; false
// when every file is exhausted or a read error ended the stream.
func (s *inputStream) fill() bool {
	for s.pending == nil {
		if s.fatal || (s.r == nil && !s.openNext()) {
			return false
		}
		s.readAhead()
	}
	return true
}

// readAhead reads one line of the current file, closing it at its end.
func (s *inputStream) readAhead() {
	line, err := s.r.ReadString(s.sep)
	if line != "" {
		text, nl := line, false
		if line[len(line)-1] == s.sep {
			text, nl = line[:len(line)-1], true
		}
		s.pending = &lineRec{text: text, nl: nl, file: s.name}
	}
	if err == nil {
		return
	}
	if !errors.Is(err, io.EOF) {
		s.readFail(s.name, err)
	}
	s.closeCurrent()
}

// openNext opens the next readable file, reporting those that are not.
func (s *inputStream) openNext() bool {
	for s.idx < len(s.files) {
		name := s.files[s.idx]
		s.idx++
		if err := s.open(name); err == nil {
			return true
		}
		if s.fatal {
			return false
		}
	}
	return false
}

// open makes name the current file; "-" is standard input.
func (s *inputStream) open(name string) error {
	s.name = name
	if name == coreutils.Stdin {
		s.r, s.closer = bufio.NewReader(s.env.Stdin), nil
		return nil
	}
	if fi, err := s.env.FS.Stat(name); err == nil && fi.IsDir() {
		s.readFail(name, syscall.EISDIR)
		return syscall.EISDIR
	}
	f, err := s.env.FS.Open(name)
	if err != nil {
		return s.fail(name, err)
	}
	s.r, s.closer = bufio.NewReader(f), f
	return nil
}

// closeCurrent closes the current file.
func (s *inputStream) closeCurrent() {
	if s.closer != nil {
		_ = s.closer.Close()
	}
	s.r, s.closer = nil, nil
}

// fail reports a file that could not be opened and marks the stream bad;
// as GNU sed does, the stream goes on with the next file and the status
// becomes 2. It returns err for the caller to pass on.
func (s *inputStream) fail(name string, err error) error {
	s.bad = true
	s.report("can't read", name, err)
	return err
}

// readFail reports a read error, which GNU sed treats as fatal: the stream
// ends after the current cycle and the status becomes 4.
func (s *inputStream) readFail(name string, err error) {
	s.fatal = true
	s.report("read error on", name, err)
}

// report prints "sed: op name: reason" on standard error.
func (s *inputStream) report(op, name string, err error) {
	coreutils.Report(s.env, "sed", &fileError{op: op, name: name, err: coreutils.CleanErr(err)})
}
