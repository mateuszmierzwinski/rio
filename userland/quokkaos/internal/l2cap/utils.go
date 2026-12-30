package l2cap

import "encoding/binary"

// Encode is the frame for `payload` on `channel`: the header, then the payload.
func Encode(channel uint16, payload []byte) ([]byte, error) {
	if len(payload) > MaxFrame-HeaderBytes {
		return nil, ErrTooLong
	}
	frame := make([]byte, HeaderBytes, HeaderBytes+len(payload))
	binary.LittleEndian.PutUint16(frame, uint16(len(payload))) // #nosec G115 -- bounded by MaxFrame above
	binary.LittleEndian.PutUint16(frame[2:], channel)
	return append(frame, payload...), nil
}

// Pieces cuts a frame into pieces of at most `most` bytes, the first first:
// what a controller that takes `most` bytes a packet is given. A `most` under
// one gives the frame whole.
func Pieces(frame []byte, most int) [][]byte {
	if most < 1 || len(frame) <= most {
		return [][]byte{frame}
	}
	out := make([][]byte, 0, len(frame)/most+1)
	for at := 0; at < len(frame); at += most {
		out = append(out, frame[at:min(at+most, len(frame))])
	}
	return out
}

// Feed takes one piece off the connection: `first` says it begins a frame.
// When the piece completes a frame, the frame and true come back. A piece
// that fits no frame, or a frame that claims more than MaxFrame, is an error
// and whatever was half put together is dropped, so the next first piece
// starts clean.
func (a *Assembler) Feed(first bool, piece []byte) (Frame, bool, error) {
	if first {
		a.buf, a.want = a.buf[:0], 0
	} else if len(a.buf) == 0 {
		return Frame{}, false, ErrOutOfStep
	}
	a.buf = append(a.buf, piece...)
	if a.want == 0 && len(a.buf) >= HeaderBytes {
		a.want = HeaderBytes + int(binary.LittleEndian.Uint16(a.buf))
	}
	switch {
	case a.want > MaxFrame || len(a.buf) > MaxFrame:
		a.buf, a.want = a.buf[:0], 0
		return Frame{}, false, ErrTooLong
	case a.want != 0 && len(a.buf) > a.want:
		a.buf, a.want = a.buf[:0], 0
		return Frame{}, false, ErrOutOfStep
	case a.want == 0 || len(a.buf) < a.want:
		return Frame{}, false, nil
	}
	frame := Frame{Channel: binary.LittleEndian.Uint16(a.buf[2:]), Payload: append([]byte(nil), a.buf[HeaderBytes:]...)}
	a.buf, a.want = a.buf[:0], 0
	return frame, true, nil
}
