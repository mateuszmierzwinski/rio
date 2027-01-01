// Package ptp speaks the Picture Transfer Protocol and its extension MTP
// to a camera or a phone: who it is, its storages, its folders, a file's
// contents (plan K10.4). It reads and never writes to the device. The
// bytes travel through a Transport; nothing here knows USB.
package ptp

import (
	"bytes"
	"io"
	"strings"
)

// session is a Device over a Transport.
type session struct {
	link Transport
	next uint32 // the next transaction's id
}

// NewDevice gives the device at the other end of link.
func NewDevice(link Transport) Device {
	return &session{link: link}
}

// limited refuses to hold more than its limit.
type limited struct {
	buf   bytes.Buffer
	limit int
}

// Write keeps the bytes, or answers ErrTooMany past the limit.
func (l *limited) Write(p []byte) (int, error) {
	if l.buf.Len()+len(p) > l.limit {
		return 0, ErrTooMany
	}
	return l.buf.Write(p)
}

// takeSome takes the next transfer that is not empty; a device may end a
// data block with an empty one.
func (s *session) takeSome() ([]byte, error) {
	for tries := 0; tries < 3; tries++ {
		b, err := s.link.Take(transferBytes)
		if err != nil || len(b) != 0 {
			return b, err
		}
	}
	return nil, ErrShort
}

// ended says whether a data block is over after the transfer `raw`: a
// block of known length when nothing is left of it, one of unknown length
// at the first transfer that is not full (a first transfer of the header
// alone is a device that sends its data apart, not an end).
func ended(unknown bool, left int64, raw []byte, first bool) bool {
	if !unknown {
		return left == 0
	}
	return len(raw) < transferBytes && (!first || len(raw) != headerBytes)
}

// nextTake is how much to ask for next: what is left of a block of known
// length, so that a device that ends it with no empty transfer is not
// waited on, and a whole transfer otherwise.
func nextTake(unknown bool, left int64) int {
	if !unknown && left < transferBytes {
		return int(left)
	}
	return transferBytes
}

// drain writes a data block to w: first is its first transfer, header
// included. A length of 0xFFFFFFFF means "until a transfer that is not full".
func (s *session) drain(head container, first []byte, w io.Writer) (int64, error) {
	unknown := head.Length == 0xFFFFFFFF
	left := int64(head.Length) - headerBytes
	raw, chunk, moved := first, first[headerBytes:], int64(0)
	for pass := 0; ; pass++ {
		if !unknown && int64(len(chunk)) > left {
			chunk = chunk[:left]
		}
		n, err := w.Write(chunk)
		moved, left = moved+int64(n), left-int64(n)
		if err != nil || ended(unknown, left, raw, pass == 0) {
			return moved, err
		}
		if raw, err = s.link.Take(nextTake(unknown, left)); err != nil {
			return moved, err
		}
		if len(raw) == 0 && !unknown {
			return moved, ErrShort
		}
		chunk = raw
	}
}

// dataThenResponse takes what follows a command: the data block, when the
// device sends one (written to w), and the transfer that holds the response.
func (s *session) dataThenResponse(w io.Writer) (int64, []byte, error) {
	b, err := s.takeSome()
	if err != nil {
		return 0, nil, err
	}
	head, err := decodeHeader(b)
	if err != nil || head.Kind != kindData {
		return 0, b, err
	}
	moved, err := s.drain(head, b, w)
	if err != nil {
		return moved, nil, err
	}
	b, err = s.takeSome()
	return moved, b, err
}

// exchange makes one transaction: the command, the data the device sends
// (to w), its response, which must be this transaction's. It answers the
// bytes of data and the response's parameters.
func (s *session) exchange(w io.Writer, code uint16, params ...uint32) (int64, []uint32, error) {
	id := s.next
	s.next++
	if err := s.link.Send(encodeCommand(code, id, params...)); err != nil {
		return 0, nil, err
	}
	moved, last, err := s.dataThenResponse(w)
	if err != nil {
		return moved, nil, err
	}
	resp, err := decodeResponse(last)
	if err != nil {
		return moved, nil, err
	}
	if resp.ID != id {
		return moved, nil, ErrMalformed
	}
	if resp.Code != respOK {
		return moved, resp.Params, &ResponseError{Operation: code, Code: resp.Code}
	}
	return moved, resp.Params, nil
}

// dataset makes a transaction whose data is small enough to hold.
func (s *session) dataset(code uint16, params ...uint32) ([]byte, error) {
	held := &limited{limit: maxDataset}
	if _, _, err := s.exchange(held, code, params...); err != nil {
		return nil, err
	}
	return held.buf.Bytes(), nil
}

// Open starts the session (one left open by a program before is taken
// over) and reads who the device is.
func (s *session) Open() (DeviceInfo, error) {
	_, _, err := s.exchange(io.Discard, opOpenSession, sessionID)
	if err != nil && !alreadyOpen(err) {
		return DeviceInfo{}, err
	}
	b, err := s.dataset(opGetDeviceInfo)
	if err != nil {
		return DeviceInfo{}, err
	}
	return decodeDeviceInfo(b)
}

// Close ends the session.
func (s *session) Close() error {
	_, _, err := s.exchange(io.Discard, opCloseSession)
	return err
}

// Storages lists the storages. A locked phone has none: ErrLocked.
func (s *session) Storages() ([]Storage, error) {
	b, err := s.dataset(opGetStorageIDs)
	if err != nil {
		return nil, err
	}
	ids, err := decodeHandles(b)
	if err != nil {
		return nil, err
	}
	if len(ids) == 0 {
		return nil, ErrLocked
	}
	out := make([]Storage, 0, len(ids))
	for _, id := range ids {
		info, err := s.dataset(opGetStorageInfo, id)
		if err != nil {
			return nil, err
		}
		st, err := decodeStorageInfo(id, info)
		if err != nil {
			return nil, err
		}
		out = append(out, st)
	}
	return out, nil
}

// Children lists a folder's files and folders.
func (s *session) Children(storage, folder uint32) ([]Object, error) {
	b, err := s.dataset(opGetObjectHandles, storage, 0, folder)
	if err != nil {
		return nil, err
	}
	handles, err := decodeHandles(b)
	if err != nil {
		return nil, err
	}
	out := make([]Object, 0, len(handles))
	for _, h := range handles {
		info, err := s.dataset(opGetObjectInfo, h)
		if err != nil {
			return nil, err
		}
		o, err := decodeObjectInfo(h, info)
		if err != nil {
			return nil, err
		}
		out = append(out, o)
	}
	return out, nil
}

// Fetch writes an object's contents to w.
func (s *session) Fetch(handle uint32, w io.Writer) (int64, error) {
	moved, _, err := s.exchange(w, opGetObject, handle)
	return moved, err
}

// Find walks a path of names ("DCIM/Camera/a.jpg") down from a storage's
// top; names are compared without regard to case, as phones' storages are.
func Find(d Device, storage uint32, path string) (Object, error) {
	at := Object{Handle: RootFolder, Storage: storage, Format: FormatFolder}
	for _, name := range strings.Split(strings.Trim(path, "/"), "/") {
		if name == "" {
			continue
		}
		children, err := d.Children(storage, at.Handle)
		if err != nil {
			return Object{}, err
		}
		found := false
		for _, c := range children {
			if strings.EqualFold(c.Name, name) {
				at, found = c, true
				break
			}
		}
		if !found {
			return Object{}, ErrNotFound
		}
	}
	return at, nil
}
