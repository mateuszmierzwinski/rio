package ftp

import (
	"bytes"
	"errors"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// listCmd is LIST (ls -l lines) or, namesOnly, NLST (bare names) of a
// directory or a single file, sent over the data connection.
type listCmd struct{ namesOnly bool }

func (l listCmd) handle(s *session, arg string) {
	entries, err := s.listEntries(s.resolve(stripListOptions(arg)), true)
	if err != nil {
		s.replyError(err)
		return
	}
	body := formatNames(entries)
	if !l.namesOnly {
		body = formatList(entries, time.Now())
	}
	s.sendBody(body)
}

// mlsdCmd is the machine listing of a directory (RFC 3659 §7); a file is
// refused 501 as the RFC asks.
type mlsdCmd struct{}

func (mlsdCmd) handle(s *session, arg string) {
	entries, err := s.listEntries(s.resolve(arg), false)
	if errors.Is(err, fsys.ErrNotDir) {
		s.reply(501, msgNotDir)
		return
	}
	if err != nil {
		s.replyError(err)
		return
	}
	s.sendBody(formatMLSD(entries))
}

// mlstCmd describes one entry over the control connection (RFC 3659 §7).
type mlstCmd struct{}

func (mlstCmd) handle(s *session, arg string) {
	t := s.resolve(arg)
	e, err := s.statTarget(t)
	if err != nil {
		s.replyError(err)
		return
	}
	s.replyLines(250, "Listing "+t.path, []string{formatFacts(e) + " " + t.path}, "End")
}

// sendBody sends a listing over the data connection.
func (s *session) sendBody(body []byte) {
	s.startTransfer(&sendJob{r: bytes.NewReader(body)})
}
