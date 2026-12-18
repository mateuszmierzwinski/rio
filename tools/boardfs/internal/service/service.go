// Package service is the boardfs protocol's logic, with no knowledge of
// sockets or of any particular filesystem.
package service

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"strconv"

	"mattmierzwinski.com/rio/tools/boardfs/internal/proto"
)

// Service answers boardfs commands against a Files.
type Service struct {
	files Files
	clock Clock
}

// New returns a Service as the interface, so a caller cannot reach past it.
func New(files Files, clock Clock) *Service {
	return &Service{files: files, clock: clock}
}

// Serve handles commands on one connection until the peer goes away.
//
// **One command at a time, and a payload read whole before the next command
// is parsed.** A protocol that allowed otherwise would need framing, and the
// failure of getting it wrong is a client's file content being interpreted
// as commands — which on a service that can write files is worse than a
// parse error.
func (s *Service) Serve(rw io.ReadWriter) error {
	r := bufio.NewReader(rw)
	for {
		line, err := r.ReadString('\n')
		if err != nil {
			if errors.Is(err, io.EOF) {
				return nil
			}
			return err
		}
		req, err := proto.ParseRequest(line)
		if err != nil {
			if wErr := proto.WriteErr(rw, err.Error()); wErr != nil {
				return wErr
			}
			continue
		}
		if err := s.dispatch(rw, r, req); err != nil {
			return err
		}
	}
}

// dispatch runs one request. It returns an error only when the connection
// itself is unusable: a refused command is a reply, not a failure.
func (s *Service) dispatch(w io.Writer, r *bufio.Reader, req proto.Request) error {
	switch req.Verb {
	case proto.CmdPing:
		return proto.WriteOK(w, strconv.FormatInt(s.clock.UptimeNanos(), 10))
	case proto.CmdList:
		return s.list(w, req.Path)
	case proto.CmdStat:
		return s.stat(w, req.Path)
	case proto.CmdGet:
		return s.get(w, req.Path)
	case proto.CmdPut:
		return s.put(w, r, req)
	case proto.CmdMkdir:
		return s.simple(w, s.files.Mkdir(req.Path))
	case proto.CmdRm:
		return s.simple(w, s.files.Remove(req.Path))
	default:
		return proto.WriteErr(w, "unknown command "+req.Verb)
	}
}

func (s *Service) simple(w io.Writer, err error) error {
	if err != nil {
		return proto.WriteErr(w, err.Error())
	}
	return proto.WriteOK(w)
}

func (s *Service) list(w io.Writer, path string) error {
	entries, err := s.files.List(path)
	if err != nil {
		return proto.WriteErr(w, err.Error())
	}
	if err := proto.WriteOK(w, strconv.Itoa(len(entries))); err != nil {
		return err
	}
	for _, e := range entries {
		kind := 'f'
		if e.IsDir {
			kind = 'd'
		}
		if _, err := fmt.Fprintf(w, "%c %d %s\n", kind, e.Size, e.Name); err != nil {
			return err
		}
	}
	return nil
}

func (s *Service) stat(w io.Writer, path string) error {
	info, err := s.files.Stat(path)
	if err != nil {
		return proto.WriteErr(w, err.Error())
	}
	return proto.WriteOK(w, strconv.FormatInt(info.Size, 10),
		"0"+strconv.FormatUint(uint64(info.Mode), 8), info.Digest)
}

func (s *Service) get(w io.Writer, path string) error {
	info, err := s.files.Stat(path)
	if err != nil {
		return proto.WriteErr(w, err.Error())
	}
	if info.IsDir {
		return proto.WriteErr(w, path+" is a directory")
	}
	body, err := s.files.Open(path)
	if err != nil {
		return proto.WriteErr(w, err.Error())
	}
	defer func() { _ = body.Close() }()
	/* **The length comes from the stat, and exactly that many bytes are
	 * sent.** A reader that had to find the end itself could not tell a
	 * truncated transfer from a complete one, which on a tool used to
	 * replace binaries is the failure that matters. */
	if err := proto.WriteOK(w, strconv.FormatInt(info.Size, 10)); err != nil {
		return err
	}
	_, err = io.CopyN(w, body, info.Size)
	return err
}

func (s *Service) put(w io.Writer, r *bufio.Reader, req proto.Request) error {
	dst, err := s.files.Create(req.Path)
	if err != nil {
		/* **The body is still drained.** The client has already begun
		 * sending, so a refusal that left those bytes in the stream would
		 * have the next command parsed out of the middle of a file. */
		_, _ = io.CopyN(io.Discard, r, req.Size)
		return proto.WriteErr(w, err.Error())
	}
	written, copyErr := io.CopyN(dst, r, req.Size)
	closeErr := dst.Close()
	if copyErr != nil {
		return proto.WriteErr(w, fmt.Sprintf("wrote %d of %d bytes: %v", written, req.Size, copyErr))
	}
	if closeErr != nil {
		return proto.WriteErr(w, closeErr.Error())
	}
	return proto.WriteOK(w)
}
