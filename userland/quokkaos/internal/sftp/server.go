package sftp

import (
	"encoding/binary"
	"errors"
	"io"
	"strconv"
)

// Server serves SFTP sessions over a FileSystem; relative paths start at home.
type Server struct {
	fs   FileSystem
	home string
	log  Logger
}

// New builds a server.
func New(fsys FileSystem, home string, log Logger) *Server {
	return &Server{fs: fsys, home: home, log: log}
}

// session is one client's open handles.
type session struct {
	fs      FileSystem
	home    string
	handles map[string]*openHandle
	next    uint64
}

// openHandle is an open file, or a directory being listed.
type openHandle struct {
	path    string
	file    File
	entries []nameEntry // a directory's remaining entries
	isDir   bool
}

// Serve runs one session on rw until the client closes it; every handle
// still open is closed on the way out.
func (s *Server) Serve(rw io.ReadWriter) error {
	ses := &session{fs: s.fs, home: s.home, handles: map[string]*openHandle{}}
	defer ses.closeAll()
	if err := handshake(rw); err != nil {
		return err
	}
	for {
		pkt, err := readPacket(rw)
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
		if _, err := rw.Write(ses.dispatch(pkt)); err != nil {
			return err
		}
	}
}

// handshake reads INIT and answers VERSION.
func handshake(rw io.ReadWriter) error {
	pkt, err := readPacket(rw)
	if err != nil {
		return err
	}
	if len(pkt) < 5 || pkt[0] != fxpInit {
		return ErrNoInit
	}
	_, err = rw.Write(versionReply())
	return err
}

// readPacket reads one length-prefixed packet, refusing one over maxPacket.
func readPacket(r io.Reader) ([]byte, error) {
	var head [4]byte
	if _, err := io.ReadFull(r, head[:]); err != nil {
		return nil, err
	}
	n := binary.BigEndian.Uint32(head[:])
	switch {
	case n == 0:
		return nil, ErrBadPacket
	case n > maxPacket:
		return nil, ErrPacketTooLarge
	}
	pkt := make([]byte, n)
	if _, err := io.ReadFull(r, pkt); err != nil {
		return nil, ErrBadPacket
	}
	return pkt, nil
}

// dispatch answers one packet.
func (s *session) dispatch(pkt []byte) []byte {
	r := &reader{buf: pkt[1:]}
	id := r.uint32()
	if r.err != nil {
		return statusReply(0, statusBadMessage, "bad message")
	}
	h, ok := handlers[pkt[0]]
	if !ok {
		return errorReply(id, errOpUnsupported)
	}
	return h.handle(s, id, r)
}

// add stores an open handle under a new name.
func (s *session) add(h *openHandle) (string, error) {
	if len(s.handles) >= maxHandles {
		return "", ErrTooManyHandles
	}
	s.next++
	name := strconv.FormatUint(s.next, 10)
	s.handles[name] = h
	return name, nil
}

// lookup finds an open handle.
func (s *session) lookup(name string) (*openHandle, error) {
	h, ok := s.handles[name]
	if !ok {
		return nil, ErrUnknownHandle
	}
	return h, nil
}

// release closes and forgets a handle.
func (s *session) release(name string) error {
	h, err := s.lookup(name)
	if err != nil {
		return err
	}
	delete(s.handles, name)
	if h.file != nil {
		return h.file.Close()
	}
	return nil
}

// closeAll closes every handle the client left open.
func (s *session) closeAll() {
	for name := range s.handles {
		_ = s.release(name)
	}
}

// path reads a path field and resolves it against home.
func (s *session) path(r *reader) string { return resolve(s.home, r.string()) }
