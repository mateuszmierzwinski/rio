// Package proto frames netfs protobuf messages on a TCP stream:
//
//	magic u32 ("MKFS") | length u32 | protobuf bytes
//
// little-endian, one Request answered by one Response, in order.
package proto

import (
	"encoding/binary"
	"errors"
	"io"

	gproto "google.golang.org/protobuf/proto"

	"mattmierzwinski.com/rio/tools/netfs/proto/netfspb"
)

// Magic opens every frame in both directions: "MKFS".
const Magic uint32 = 0x53464b4d

// MaxIO bounds one READ or WRITE; MaxFrame one encoded message.
const (
	MaxIO    = 65536
	MaxFrame = MaxIO + 4096
)

// ErrFrame is a frame that is not netfs or breaks a bound.
var ErrFrame = errors.New("netfs: malformed frame")

// ReadRequest decodes one framed Request, refusing oversized frames before
// allocating for them.
func ReadRequest(r io.Reader) (*netfspb.Request, error) {
	var h [8]byte
	if _, err := io.ReadFull(r, h[:]); err != nil {
		return nil, err
	}
	n := binary.LittleEndian.Uint32(h[4:])
	if binary.LittleEndian.Uint32(h[0:]) != Magic || n > MaxFrame {
		return nil, ErrFrame
	}
	b := make([]byte, n)
	if _, err := io.ReadFull(r, b); err != nil {
		return nil, err
	}
	req := &netfspb.Request{}
	if err := gproto.Unmarshal(b, req); err != nil {
		return nil, ErrFrame
	}
	return req, nil
}

// WriteResponse sends one framed Response.
func WriteResponse(w io.Writer, resp *netfspb.Response) error {
	b, err := gproto.Marshal(resp)
	if err != nil {
		return err
	}
	var h [8]byte
	binary.LittleEndian.PutUint32(h[0:], Magic)
	binary.LittleEndian.PutUint32(h[4:], uint32(len(b)))
	if _, err := w.Write(h[:]); err != nil {
		return err
	}
	_, err = w.Write(b)
	return err
}
