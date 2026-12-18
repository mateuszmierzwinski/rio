package shell

import (
	"io"
	"io/fs"
	"os"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// redirHandlers performs each redirection operator.
var redirHandlers = map[syntax.RedirOp]redirHandler{
	syntax.RedirIn:         openRedir{flag: os.O_RDONLY},
	syntax.RedirOut:        openRedir{flag: os.O_WRONLY | os.O_CREATE | os.O_TRUNC, clobberCheck: true},
	syntax.RedirClobber:    openRedir{flag: os.O_WRONLY | os.O_CREATE | os.O_TRUNC},
	syntax.RedirAppend:     openRedir{flag: os.O_WRONLY | os.O_CREATE | os.O_APPEND},
	syntax.RedirReadWrite:  openRedir{flag: os.O_RDWR | os.O_CREATE},
	syntax.RedirDupIn:      dupRedir{},
	syntax.RedirDupOut:     dupRedir{},
	syntax.RedirHereDoc:    hereDocRedir{},
	syntax.RedirHereDocTab: hereDocRedir{},
}

// redirect performs redirections on top of the current descriptors and
// returns how to undo them. On failure nothing is left changed and the
// error has been reported.
func (s *Shell) redirect(rs []*syntax.Redirect) (func(), error) {
	if len(rs) == 0 {
		return func() { /* nothing was redirected, so nothing to undo */ }, nil
	}
	saved := s.fds
	var opened []io.Closer
	undo := func() {
		s.fds = saved
		closeAll(opened)
	}
	for _, r := range rs {
		closer, err := s.redirectOne(r)
		if closer != nil {
			opened = append(opened, closer)
		}
		if err != nil {
			undo()
			return nil, err
		}
	}
	return undo, nil
}

// redirectOne performs one redirection.
func (s *Shell) redirectOne(r *syntax.Redirect) (io.Closer, error) {
	ref, err := s.redirRef(r)
	if err != nil {
		return nil, err
	}
	if ref.fd >= maxFds {
		s.errorf("%d: %s", ref.fd, errText(errBadFd))
		return nil, errBadFd
	}
	entry, closer, err := redirHandlers[r.Op].apply(s, ref)
	if err != nil {
		return closer, err
	}
	s.fds[ref.fd] = entry
	return closer, nil
}

// redirRef resolves the descriptor and expands the target (not for a
// here-document, whose target is its delimiter).
func (s *Shell) redirRef(r *syntax.Redirect) (redirRef, error) {
	ref := redirRef{r: r, fd: r.Fd}
	if ref.fd < 0 {
		ref.fd = defaultFd(r.Op)
	}
	if r.Op == syntax.RedirHereDoc || r.Op == syntax.RedirHereDocTab {
		return ref, nil
	}
	target, err := s.expandString(s.tilde(r.Target))
	ref.target = target
	return ref, err
}

// defaultFd is the descriptor an operator applies to when none is named.
func defaultFd(op syntax.RedirOp) int {
	switch op {
	case syntax.RedirIn, syntax.RedirReadWrite, syntax.RedirDupIn, syntax.RedirHereDoc, syntax.RedirHereDocTab:
		return 0
	}
	return 1
}

type (
	// openRedir opens a file: < > >| >> <>. clobberCheck is > under set -C.
	openRedir struct {
		flag         int
		clobberCheck bool
	}
	// dupRedir copies or closes a descriptor: <& >&.
	dupRedir struct{}
	// hereDocRedir reads a here-document: << <<-.
	hereDocRedir struct{}
)

// apply opens the target file.
func (o openRedir) apply(s *Shell, ref redirRef) (*fdEntry, io.Closer, error) {
	path := s.abs(ref.target)
	if o.clobberCheck && s.opts[optNoclobber] && isRegularFile(s, path) {
		s.errorf(msgNamed, ref.target, errNoClobber)
		return nil, nil, errNoClobber
	}
	f, err := s.fs.Open(path, o.flag, fs.FileMode(0o666&^s.umask))
	if err != nil {
		s.errorf(msgNamed, ref.target, errText(err))
		return nil, nil, err
	}
	return fileEntry(f), f, nil
}

// apply makes the descriptor a copy of another, or closes it with -.
func (dupRedir) apply(s *Shell, ref redirRef) (*fdEntry, io.Closer, error) {
	if ref.target == "-" {
		return nil, nil, nil
	}
	n, err := strconv.Atoi(ref.target)
	if err != nil || n < 0 || n >= maxFds || s.fds[n] == nil {
		s.errorf(msgNamed, ref.target, errText(errBadFd))
		return nil, nil, errBadFd
	}
	return s.fds[n], nil, nil
}

// apply expands the body (unless its delimiter was quoted) and reads it.
func (hereDocRedir) apply(s *Shell, ref redirRef) (*fdEntry, io.Closer, error) {
	if ref.r.HereDoc == nil {
		return readerEntry(strings.NewReader("")), nil, nil
	}
	body, err := s.expandString(ref.r.HereDoc)
	if err != nil {
		return nil, nil, err
	}
	return readerEntry(strings.NewReader(body)), nil, nil
}

// isRegularFile reports whether path is an existing regular file.
func isRegularFile(s *Shell, path string) bool {
	fi, err := s.fs.Stat(path)
	return err == nil && fi.Mode().IsRegular()
}
