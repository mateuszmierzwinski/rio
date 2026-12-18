// Package proto is the wire format boardfs speaks: one text command per
// line, a reply line that begins OK or ERR, and a payload whose length the
// reply states.
//
// It is deliberately dull. The board's files are small and the link is a
// quiet LAN, so none of rsync's negotiation or delta machinery would earn
// its place — and a format this plain can be driven by hand with nc when the
// client is the thing under suspicion, which is the case a test instrument
// most needs to survive.
package proto

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"strconv"
	"strings"
)

// The commands. Kept as constants rather than written inline so that the
// client and the server cannot disagree about a spelling — the one class of
// bug a text protocol invites.
const (
	CmdList  = "LIST"
	CmdStat  = "STAT"
	CmdGet   = "GET"
	CmdPut   = "PUT"
	CmdMkdir = "MKDIR"
	CmdRm    = "RM"
	CmdPing  = "PING"
)

// MaxPayload bounds a single transfer. The board has 8 GiB and this is a
// tool for binaries and logs, so anything larger is a mistake rather than a
// request — and a server that trusted a length from the network would let one
// bad client exhaust it.
const MaxPayload = 64 << 20

// ErrRemote is what the server said, carried back verbatim. Separate from a
// transport failure because the two want different reactions: a remote error
// means the command was understood and refused, which is information.
type ErrRemote struct{ Message string }

func (e *ErrRemote) Error() string { return "boardfs: " + e.Message }

// Entry is one name in a directory.
type Entry struct {
	Kind rune // 'd', 'f', or '?'
	Size int64
	Name string
}

// Request is a parsed command line.
type Request struct {
	Verb string
	Path string
	Size int64 // PUT only
}

// ParseRequest reads one command.
//
// A command's path may contain spaces, so only PUT — which has a trailing
// size — splits from the right. Getting that backwards would make every path
// with a space in it a protocol error, and the board's own card has one.
func ParseRequest(line string) (Request, error) {
	line = strings.TrimRight(line, "\r\n")
	verb, rest, found := strings.Cut(line, " ")
	verb = strings.ToUpper(verb)
	if verb == CmdPing {
		return Request{Verb: verb}, nil
	}
	if !found || rest == "" {
		return Request{}, errors.New("a " + verb + " needs a path")
	}
	if verb != CmdPut {
		return Request{Verb: verb, Path: rest}, nil
	}
	path, sizeText, ok := cutLast(rest, " ")
	if !ok {
		return Request{}, errors.New("a PUT needs a path and a size")
	}
	size, err := strconv.ParseInt(sizeText, 10, 64)
	if err != nil || size < 0 || size > MaxPayload {
		return Request{}, errors.New("a PUT's size must be 0.." + strconv.Itoa(MaxPayload))
	}
	return Request{Verb: verb, Path: path, Size: size}, nil
}

// cutLast splits around the final occurrence of sep.
func cutLast(s, sep string) (before, after string, found bool) {
	i := strings.LastIndex(s, sep)
	if i < 0 {
		return s, "", false
	}
	return s[:i], s[i+len(sep):], true
}

// WriteOK sends a success reply with optional fields.
func WriteOK(w io.Writer, fields ...string) error {
	line := "OK"
	for _, f := range fields {
		line += " " + f
	}
	_, err := fmt.Fprintf(w, "%s\n", line)
	return err
}

// WriteErr sends a refusal. The message is one line by construction: a
// newline in it would be read as the start of a payload.
func WriteErr(w io.Writer, message string) error {
	_, err := fmt.Fprintf(w, "ERR %s\n", strings.ReplaceAll(message, "\n", "; "))
	return err
}

// ReadReply reads one reply line and returns its fields after OK, or an
// *ErrRemote when the server refused.
func ReadReply(r *bufio.Reader) ([]string, error) {
	line, err := r.ReadString('\n')
	if err != nil {
		return nil, err
	}
	line = strings.TrimRight(line, "\r\n")
	if strings.HasPrefix(line, "ERR ") {
		return nil, &ErrRemote{Message: strings.TrimPrefix(line, "ERR ")}
	}
	if line != "OK" && !strings.HasPrefix(line, "OK ") {
		return nil, fmt.Errorf("boardfs: unintelligible reply %q", line)
	}
	return strings.Fields(strings.TrimPrefix(line, "OK")), nil
}
