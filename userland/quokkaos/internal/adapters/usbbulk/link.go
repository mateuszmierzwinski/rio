// Package usbbulk is the adapter to the kernel's /dev/usbbulk: a phone's
// or a camera's bulk endpoints in a program's hands (plan K10.4). One
// request is one write, and its answer is the next read.
package usbbulk

import (
	"encoding/binary"
	"io"
)

// link is a Link over the kernel's node.
type link struct {
	port io.ReadWriter
	at   Interface
	buf  []byte
}

// Open makes the interface's endpoints ready through port (the opened
// device node) and gives the link to them.
func Open(port io.ReadWriter, at Interface) (Link, error) {
	l := &link{port: port, at: at, buf: make([]byte, answerHead+TransferMax)}
	if _, err := l.ask(encodeOpen(at), requestOpen); err != nil {
		return nil, err
	}
	return l, nil
}

// ask writes a request and reads its answer's payload. The payload is the
// link's own buffer: good until the next request.
func (l *link) ask(request []byte, kind uint8) ([]byte, error) {
	if _, err := l.port.Write(request); err != nil {
		return nil, err
	}
	n, err := l.port.Read(l.buf)
	if err != nil {
		return nil, err
	}
	return decodeAnswer(l.buf[:n], kind, l.at.Device)
}

// Send sends data as one transfer; all of it must go.
func (l *link) Send(data []byte) error {
	if len(data) == 0 || len(data) > TransferMax {
		return ErrTooLong
	}
	moved, err := l.ask(encodeSend(l.at.Device, data), requestSend)
	if err != nil {
		return err
	}
	if len(moved) != 4 || int(binary.LittleEndian.Uint32(moved)) != len(data) {
		return ErrAnswer
	}
	return nil
}

// Take takes one transfer of at most max bytes, as a copy.
func (l *link) Take(max int) ([]byte, error) {
	if max <= 0 || max > TransferMax {
		return nil, ErrTooLong
	}
	got, err := l.ask(encodeTake(l.at.Device, max), requestTake)
	if err != nil {
		return nil, err
	}
	return append([]byte(nil), got...), nil
}

// Control makes a control request of the device.
func (l *link) Control(kind, request uint8, value, index, length uint16, data []byte) ([]byte, error) {
	if int(length) > controlMax || (kind&0x80 == 0 && len(data) != int(length)) {
		return nil, ErrTooLong
	}
	got, err := l.ask(encodeControl(l.at.Device, kind, request, value, index, length, data), answerControl)
	if err != nil {
		return nil, err
	}
	return append([]byte(nil), got...), nil
}

// ClearHalts clears the halt feature of both endpoints.
func (l *link) ClearHalts() error {
	const toEndpoint, clearFeature = 0x02, 1
	for _, endpoint := range []uint8{l.at.Out, l.at.In} {
		if _, err := l.Control(toEndpoint, clearFeature, 0, uint16(endpoint), 0, nil); err != nil {
			return err
		}
	}
	return nil
}
