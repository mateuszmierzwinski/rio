package ftp

import (
	"errors"
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// retrCmd sends a file, from the REST offset when one was given.
type retrCmd struct{}

func (retrCmd) handle(s *session, arg string) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return
	}
	f, err := tree.Open(t.name)
	if err == nil {
		err = seekRest(f, s.rest)
		closeOnError(f, err)
	}
	if err != nil {
		s.replyError(err)
		return
	}
	s.startTransfer(&sendJob{r: f, closer: f})
}

// seekRest moves a file being sent to the restart offset; an offset past
// the end is errBadOffset rather than an empty transfer.
func seekRest(f fsys.ReadFile, rest int64) error {
	if rest == 0 {
		return nil
	}
	info, err := f.Stat()
	if err != nil {
		return err
	}
	if rest > info.Size {
		return errBadOffset
	}
	_, err = f.Seek(rest, io.SeekStart)
	return err
}

// closeOnError closes a file a failed command opened.
func closeOnError(c io.Closer, err error) {
	if err != nil {
		_ = c.Close()
	}
}

// storCmd stores a file: a new version through Create (atomic: a reader
// never sees half of it), or after REST n a resume through Append at n.
type storCmd struct{}

func (storCmd) handle(s *session, arg string) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return
	}
	var w fsys.WriteFile
	var err error
	if s.rest > 0 {
		w, err = appendAt(tree, t.name, s.rest)
	} else {
		w, err = tree.Create(t.name)
	}
	if err != nil {
		s.replyError(err)
		return
	}
	s.startTransfer(&recvJob{w: w})
}

// appendAt opens name for writing at offset, which must lie within it.
func appendAt(tree fsys.Tree, name string, offset int64) (fsys.WriteFile, error) {
	info, err := tree.Stat(name)
	if err != nil {
		return nil, err
	}
	if info.Dir {
		return nil, fsys.ErrIsDir
	}
	if offset > info.Size {
		return nil, errBadOffset
	}
	return tree.Append(name, offset)
}

// appeCmd appends to a file, creating it when it is missing.
type appeCmd struct{}

func (appeCmd) handle(s *session, arg string) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return
	}
	w, err := appendAtEnd(tree, t.name)
	if err != nil {
		s.replyError(err)
		return
	}
	s.startTransfer(&recvJob{w: w})
}

// appendAtEnd opens name for writing at its end (0 when it does not exist).
func appendAtEnd(tree fsys.Tree, name string) (fsys.WriteFile, error) {
	info, err := tree.Stat(name)
	switch {
	case errors.Is(err, fsys.ErrNotFound):
		return tree.Append(name, 0)
	case err != nil:
		return nil, err
	case info.Dir:
		return nil, fsys.ErrIsDir
	}
	return tree.Append(name, info.Size)
}

// restCmd sets the offset the next RETR or STOR starts at (RFC 3659 §5).
type restCmd struct{}

func (restCmd) handle(s *session, arg string) {
	n, err := parseRest(arg)
	if err != nil {
		s.reply(501, msgArgSyntax)
		return
	}
	s.rest = n
	s.reply(350, fmt.Sprintf(msgRestart, n))
}

// aborCmd aborts the running transfer: its goroutine answers 426, then
// ABOR itself 226. With nothing running it answers 225 and drops a
// prepared data connection.
type aborCmd struct{}

func (aborCmd) handle(s *session, _ string) {
	if s.abortTransfer() {
		s.reply(226, msgAborOK)
		return
	}
	s.closeData()
	s.reply(225, msgNoTransfer)
}
