package ftp

import (
	"bytes"
	"fmt"
	"net"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Reply texts. None carries a version (Rule 28.3), a host path or OS text.
const (
	msgBanner         = "fssd FTP server ready."
	msgGoodbye        = "Goodbye."
	msgOK             = "Command okay."
	msgSyntax         = "Syntax error, command unrecognized."
	msgArgSyntax      = "Syntax error in parameters or arguments."
	msgNotImplemented = "Command not implemented."
	msgLoginFirst     = "Please login with USER and PASS."
	msgUserFirst      = "Login with USER first."
	msgNeedPassword   = "Password required."
	msgLoggedIn       = "Login successful."
	msgAlreadyIn      = "Already logged in."
	msgLoginIncorrect = "Login incorrect."
	msgNoAnonymous    = "Anonymous login is not allowed."
	msgTooManyFails   = "Too many failed logins; closing connection."
	msgLocked         = "Too many failed attempts; try again later."
	msgUnavailable    = "Service not available; closing connection."
	msgTooMany        = "Too many connections; try again later."
	msgTimeout        = "Timeout; closing connection."
	msgLineTooLong    = "Command line too long; closing connection."
	msgSystem         = "UNIX Type: L8"
	msgPermission     = "Permission denied."
	msgNotFound       = "No such file or directory."
	msgExists         = "File exists."
	msgBadName        = "File name not allowed."
	msgIsDir          = "Is a directory."
	msgNotDir         = "Not a directory."
	msgNotEmpty       = "Directory not empty."
	msgNoSpace        = "Insufficient storage space."
	msgLocalError     = "Requested action aborted: local error in processing."
	msgBadOffset      = "Restart offset is past the end of the file."
	msgAcrossShares   = "Cannot rename across shares."
	msgNoData         = "Use PASV or EPSV first."
	msgDataOpen       = "Cannot open data connection."
	msgOpening        = "Opening data connection."
	msgComplete       = "Transfer complete."
	msgAborted        = "Connection closed; transfer aborted."
	msgAborOK         = "ABOR command successful."
	msgNoTransfer     = "No transfer to abort."
	msgInProgress     = "Transfer in progress."
	msgActiveOff      = "Active mode is disabled; use PASV or EPSV."
	msgIllegalPort    = "Illegal PORT command."
	msgEPSVAll        = "EPSV ALL in effect."
	msgEPSVAllOK      = "EPSV ALL accepted."
	msgUseEPSV        = "PASV is IPv4 only; use EPSV."
	msgNoPassive      = "Cannot open passive connection."
	msgNetProto       = "Network protocol not supported, use (%d)"
	msgRestart        = "Restarting at %d. Send STOR or RETR."
	msgRenameReady    = "File exists, ready for destination name."
	msgRnfrFirst      = "RNFR required first."
	msgActionOK       = "Requested file action okay, completed."
	msgDirChanged     = "Directory changed."
	msgAllo           = "No storage allocation necessary."
	msgUTF8           = "UTF8 mode is always on."
	msgMLSTOpts       = "MLST OPTS type;size;modify;perm;"
	msgModeS          = "Mode set to S."
	msgStruF          = "Structure set to F."
	msgUnsupported    = "Parameter not implemented."
	msgCannotChange   = "Cannot change user."
	msgNotFile        = "Not a regular file."
	msgTypeA          = "Type set to A."
	msgTypeI          = "Type set to I."
)

// errorReplies is the one table errors are answered from, first match wins.
var errorReplies = []errorReply{
	{shares.ErrNoShare, 550, msgNotFound},
	{fsys.ErrNotFound, 550, msgNotFound},
	{fsys.ErrReadOnly, 550, msgPermission},
	{errVirtualRoot, 550, msgPermission},
	{fsys.ErrExists, 550, msgExists},
	{fsys.ErrIsDir, 550, msgIsDir},
	{fsys.ErrNotDir, 550, msgNotDir},
	{fsys.ErrNotEmpty, 550, msgNotEmpty},
	{fsys.ErrInvalidName, 553, msgBadName},
	{fsys.ErrNoSpace, 552, msgNoSpace},
	{errBadOffset, 554, msgBadOffset},
	{errAcrossShares, 553, msgAcrossShares},
	{errDataOpen, 425, msgDataOpen},
}

// mlsxTime is the RFC 3659 time-val layout (always UTC).
const mlsxTime = "20060102150405"

// sixMonths is how old an entry may be before LIST shows its year, not time.
const sixMonths = 182 * 24 * time.Hour

// formatReply is one single-line reply, text sanitized.
func formatReply(code int, text string) string {
	return strconv.Itoa(code) + " " + sanitizeText(text) + "\r\n"
}

// formatMultiline is a multi-line reply (RFC 959 §4.2): "code-head", every
// line indented by a space so none can pose as the last, then "code tail".
func formatMultiline(code int, head string, lines []string, tail string) string {
	var b strings.Builder
	c := strconv.Itoa(code)
	b.WriteString(c + "-" + sanitizeText(head) + "\r\n")
	for _, l := range lines {
		b.WriteString(" " + sanitizeText(l) + "\r\n")
	}
	b.WriteString(c + " " + sanitizeText(tail) + "\r\n")
	return b.String()
}

// formatPASV is a 227 reply's text for an IPv4 address and port.
func formatPASV(ip net.IP, port int) string {
	v4 := ip.To4()
	return fmt.Sprintf("Entering Passive Mode (%d,%d,%d,%d,%d,%d).",
		v4[0], v4[1], v4[2], v4[3], port>>8, port&0xff)
}

// formatEPSV is a 229 reply's text (RFC 2428).
func formatEPSV(port int) string {
	return fmt.Sprintf("Entering Extended Passive Mode (|||%d|)", port)
}

// modeString is an entry's ls-style mode, reflecting the share's permission.
func modeString(e entry) string {
	w := fsys.CanWrite(e.perm)
	switch {
	case e.info.Dir && w:
		return "drwxr-xr-x"
	case e.info.Dir:
		return "dr-xr-xr-x"
	case w:
		return "-rw-r--r--"
	default:
		return "-r--r--r--"
	}
}

// listTime is LIST's date column: time for the last six months, else year.
func listTime(t, now time.Time) string {
	if now.Sub(t) < sixMonths && t.Sub(now) < sixMonths {
		return t.Format("Jan _2 15:04")
	}
	return t.Format("Jan _2  2006")
}

// formatListLine is one LIST line (the "ls -l" shape every client parses).
func formatListLine(e entry, now time.Time) string {
	return fmt.Sprintf("%s 1 fssd fssd %13d %s %s\r\n",
		modeString(e), e.info.Size, listTime(e.info.ModTime.UTC(), now), sanitizeText(e.info.Name))
}

// listLines is a listing as reply lines (STAT), line ends removed.
func listLines(entries []entry, now time.Time) []string {
	out := make([]string, 0, len(entries))
	for _, e := range entries {
		out = append(out, strings.TrimSuffix(formatListLine(e, now), "\r\n"))
	}
	return out
}

// formatList is a LIST data-connection body.
func formatList(entries []entry, now time.Time) []byte {
	var b bytes.Buffer
	for _, e := range entries {
		b.WriteString(formatListLine(e, now))
	}
	return b.Bytes()
}

// formatNames is an NLST body: one name per line.
func formatNames(entries []entry) []byte {
	var b bytes.Buffer
	for _, e := range entries {
		b.WriteString(sanitizeText(e.info.Name) + "\r\n")
	}
	return b.Bytes()
}

// permFacts is an entry's RFC 3659 perm fact: what this caller may do.
func permFacts(e entry) string {
	w := fsys.CanWrite(e.perm)
	switch {
	case e.info.Dir && w && e.fixed:
		return "celmp"
	case e.info.Dir && w:
		return "cdeflmp"
	case e.info.Dir:
		return "el"
	case w:
		return "adfrw"
	default:
		return "r"
	}
}

// formatFacts is an entry's MLSx fact list, ending in ";".
func formatFacts(e entry) string {
	kind := "file"
	if e.info.Dir {
		kind = "dir"
	}
	f := "type=" + kind + ";"
	if !e.info.Dir {
		f += "size=" + strconv.FormatInt(e.info.Size, 10) + ";"
	}
	if !e.info.ModTime.IsZero() {
		f += "modify=" + e.info.ModTime.UTC().Format(mlsxTime) + ";"
	}
	return f + "perm=" + permFacts(e) + ";"
}

// formatMLSD is an MLSD data-connection body.
func formatMLSD(entries []entry) []byte {
	var b bytes.Buffer
	for _, e := range entries {
		b.WriteString(formatFacts(e) + " " + sanitizeText(e.info.Name) + "\r\n")
	}
	return b.Bytes()
}

// formatMDTM is an MDTM reply's text.
func formatMDTM(t time.Time) string {
	return t.UTC().Format(mlsxTime)
}

// reply sends one single-line reply. Replies come from the control loop and
// the transfer goroutine, so the writer is guarded; a client that does not
// read is cut off by the write deadline.
func (s *session) reply(code int, text string) {
	s.send(formatReply(code, text))
}

// replyLines sends a multi-line reply.
func (s *session) replyLines(code int, head string, lines []string, tail string) {
	s.send(formatMultiline(code, head, lines, tail))
}

// replyError answers an error from the fixed table: never its text.
func (s *session) replyError(err error) {
	code, text := replyForError(err)
	s.reply(code, text)
}

// send writes and flushes one reply under the write lock; on failure the
// control connection is closed, which ends the session's read loop.
func (s *session) send(msg string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	_ = s.conn.SetWriteDeadline(time.Now().Add(s.cfg.DataTimeout))
	if _, err := s.out.WriteString(msg); err == nil {
		err = s.out.Flush()
		if err == nil {
			return
		}
	}
	_ = s.conn.Close()
}
