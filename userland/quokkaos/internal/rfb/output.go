package rfb

import (
	"encoding/binary"
	"io"
)

const (
	protocolVersion   = "RFB 003.008\n"
	securityVNCAuth   = 2
	securityResultOK  = 0
	securityResultBad = 1
	msgFramebufferUpd = 0
	encodingRaw       = 0
)

// wire16 and wire32 put a count or a coordinate in an RFB field. Every
// value they take is bounded where it is made — screen dimensions are
// refused past 65,535 at ServerInit (`fitsTheWire`), rectangles are
// clamped to the screen, and reasons and names are the server's own short
// strings — so the conversions cannot truncate.
func wire16(v int) uint16 {
	return uint16(v) // #nosec G115 -- bounded by the caller, see above
}

func wire32(v int) uint32 {
	return uint32(v) // #nosec G115 -- bounded by the caller, see above
}

// fitsTheWire: RFB carries a screen's size in 16 bits.
func fitsTheWire(f Frame) bool {
	return f.Width > 0 && f.Height > 0 && f.Width <= 0xffff && f.Height <= 0xffff
}

// writeSecurityTypes offers VNC authentication and nothing else: no
// "None", so no client is let in without the password.
func writeSecurityTypes(w io.Writer) error {
	_, err := w.Write([]byte{1, securityVNCAuth})
	return err
}

// writeSecurityResult answers an authentication; a failure carries its
// reason, as RFB 3.8 requires.
func writeSecurityResult(w io.Writer, failure error) error {
	if failure == nil {
		return binary.Write(w, binary.BigEndian, uint32(securityResultOK))
	}
	return writeReason(w, securityResultBad, failure.Error())
}

// writeReason is a status word followed by a length-prefixed reason.
func writeReason(w io.Writer, status uint32, reason string) error {
	b := make([]byte, 8, 8+len(reason))
	binary.BigEndian.PutUint32(b, status)
	binary.BigEndian.PutUint32(b[4:], wire32(len(reason)))
	_, err := w.Write(append(b, reason...))
	return err
}

// writeRefusal is the version-3.8 way to turn a client away before the
// security handshake: zero security types, then the reason.
func writeRefusal(w io.Writer, reason error) error {
	b := []byte{0, 0, 0, 0}
	binary.BigEndian.PutUint32(b, wire32(len(reason.Error())))
	_, err := w.Write(append(append([]byte{0}, b...), reason.Error()...))
	return err
}

// writeServerInit announces the screen's size, the native pixel format
// and the desktop's name.
func writeServerInit(w io.Writer, f Frame, name string) error {
	b := make([]byte, 4, 24+len(name))
	binary.BigEndian.PutUint16(b, wire16(f.Width))
	binary.BigEndian.PutUint16(b[2:], wire16(f.Height))
	b = append(b, encodePixelFormat(nativeFormat)...)
	b = binary.BigEndian.AppendUint32(b, wire32(len(name)))
	_, err := w.Write(append(b, name...))
	return err
}

// writeUpdate sends rectangles of `f` in raw encoding and format `pf`.
func writeUpdate(w io.Writer, f Frame, rects []Rect, pf PixelFormat) error {
	head := []byte{msgFramebufferUpd, 0, 0, 0}
	binary.BigEndian.PutUint16(head[2:], wire16(len(rects)))
	if _, err := w.Write(head); err != nil {
		return err
	}
	for _, r := range rects {
		if err := writeRect(w, f, r, pf); err != nil {
			return err
		}
	}
	return nil
}

// writeRect is one rectangle's header and its raw pixels.
func writeRect(w io.Writer, f Frame, r Rect, pf PixelFormat) error {
	h := make([]byte, 12)
	binary.BigEndian.PutUint16(h, wire16(r.X))
	binary.BigEndian.PutUint16(h[2:], wire16(r.Y))
	binary.BigEndian.PutUint16(h[4:], wire16(r.W))
	binary.BigEndian.PutUint16(h[6:], wire16(r.H))
	binary.BigEndian.PutUint32(h[8:], encodingRaw)
	if _, err := w.Write(h); err != nil {
		return err
	}
	_, err := w.Write(convertRect(f, r, pf))
	return err
}
