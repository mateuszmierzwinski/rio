package ftp

import (
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// sizeCmd is a file's size in bytes (RFC 3659 §4; binary, always).
type sizeCmd struct{}

func (sizeCmd) handle(s *session, arg string) {
	if info, ok := s.statFile(arg); ok {
		s.reply(213, strconv.FormatInt(info.Size, 10))
	}
}

// mdtmCmd is a file's modification time, UTC (RFC 3659 §3).
type mdtmCmd struct{}

func (mdtmCmd) handle(s *session, arg string) {
	if info, ok := s.statFile(arg); ok {
		s.reply(213, formatMDTM(info.ModTime))
	}
}

// statFile describes a regular file in a share, replying 550 itself for
// anything else.
func (s *session) statFile(arg string) (fsys.Info, bool) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return fsys.Info{}, false
	}
	info, err := tree.Stat(t.name)
	if err != nil {
		s.replyError(err)
		return fsys.Info{}, false
	}
	if info.Dir {
		s.reply(550, msgNotFile)
		return fsys.Info{}, false
	}
	return info, true
}

// deleCmd deletes a file (never a directory: that is RMD).
type deleCmd struct{}

func (deleCmd) handle(s *session, arg string) {
	s.removeEntry(arg, false)
}

// rmdCmd deletes an empty directory.
type rmdCmd struct{}

func (rmdCmd) handle(s *session, arg string) {
	s.removeEntry(arg, true)
}

// removeEntry removes a file (dir false) or an empty directory (dir true),
// refusing the other kind.
func (s *session) removeEntry(arg string, dir bool) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return
	}
	info, err := tree.Stat(t.name)
	switch {
	case err != nil:
	case info.Dir && !dir:
		err = fsys.ErrIsDir
	case !info.Dir && dir:
		err = fsys.ErrNotDir
	default:
		err = tree.Remove(t.name)
	}
	if err != nil {
		s.replyError(err)
		return
	}
	s.reply(250, msgActionOK)
}

// mkdCmd makes a directory and answers its path, quoted (257).
type mkdCmd struct{}

func (mkdCmd) handle(s *session, arg string) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return
	}
	if err := tree.Mkdir(t.name); err != nil {
		s.replyError(err)
		return
	}
	s.reply(257, quotePath(t.path)+" created.")
}

// rnfrCmd names an existing entry to rename; RNTO must come next.
type rnfrCmd struct{}

func (rnfrCmd) handle(s *session, arg string) {
	tree, t, ok := s.inShare(arg)
	if !ok {
		return
	}
	if _, err := tree.Stat(t.name); err != nil {
		s.replyError(err)
		return
	}
	s.renameFrom = &t
	s.reply(350, msgRenameReady)
}

// rntoCmd renames the RNFR entry, inside its share only.
type rntoCmd struct{}

func (rntoCmd) handle(s *session, arg string) {
	from := s.renameFrom
	if from == nil {
		s.reply(503, msgRnfrFirst)
		return
	}
	tree, to, ok := s.inShare(arg)
	if !ok {
		return
	}
	err := errAcrossShares
	if to.share == from.share {
		err = tree.Rename(from.name, to.name)
	}
	if err != nil {
		s.replyError(err)
		return
	}
	s.reply(250, msgActionOK)
}
