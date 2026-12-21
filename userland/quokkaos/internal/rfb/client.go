package rfb

import (
	"crypto/des" // #nosec G502 -- VNC authentication is DES (RFC 6143 §7.2.2)
	"encoding/binary"
	"io"
	"net"
	"time"
)

// ProbeResult is what one probe of a server saw.
type ProbeResult struct {
	Width, Height int
	Name          string
	UpdateBytes   int // raw pixel bytes in the first full update
}

// clientResponse is a client's answer to a VNC challenge.
func clientResponse(challenge, password []byte) []byte {
	key := vncKey(password)
	defer clear(key)
	// VNC authentication is DES by definition (RFC 6143 §7.2.2): there is
	// no other cipher a viewer would accept. See utils.go's responseMatches.
	block, _ := des.NewCipher(key) // #nosec G405 -- nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-DES
	out := make([]byte, challengeBytes)
	block.Encrypt(out[:8], challenge[:8])
	block.Encrypt(out[8:], challenge[8:])
	return out
}

// Probe connects to `addr` as a client with `password`, reads ServerInit
// and one full update: the instrument for a server on the board. It
// returns ErrAuthFailed when the server refuses the password.
func Probe(addr string, password []byte, within time.Duration) (ProbeResult, error) {
	res, _, err := fetch(addr, password, within, false)
	return res, err
}

// Capture is Probe that keeps the update: the screen as the server sent it,
// for a screenshot taken from afar (plan E4.3).
func Capture(addr string, password []byte, within time.Duration) (ProbeResult, Frame, error) {
	return fetch(addr, password, within, true)
}

// fetch logs in, reads ServerInit and one full update, into a Frame when
// `keep` asks for one.
func fetch(addr string, password []byte, within time.Duration, keep bool) (ProbeResult, Frame, error) {
	conn, err := net.DialTimeout("tcp", addr, within)
	if err != nil {
		return ProbeResult{}, Frame{}, err
	}
	defer func() { _ = conn.Close() }()
	if err := conn.SetDeadline(time.Now().Add(within)); err != nil {
		return ProbeResult{}, Frame{}, err
	}
	if err := clientLogin(conn, password); err != nil {
		return ProbeResult{}, Frame{}, err
	}
	res, err := clientInit(conn)
	if err != nil {
		return res, Frame{}, err
	}
	f, err := screenFor(res, keep)
	if err != nil {
		return res, Frame{}, err
	}
	res.UpdateBytes, err = clientFullUpdate(conn, res.Width, res.Height, f)
	return res, frameOrNone(f), err
}

// screenFor is the Frame an update is read into, or nil when not kept; a
// screen larger than any this client takes is refused before allocating.
func screenFor(res ProbeResult, keep bool) (*Frame, error) {
	if !keep {
		return nil, nil
	}
	if res.Width <= 0 || res.Height <= 0 || res.Width > maxCaptureSide || res.Height > maxCaptureSide {
		return nil, ErrTooLarge
	}
	return &Frame{Width: res.Width, Height: res.Height, Stride: res.Width * 4, Pix: make([]byte, res.Width*res.Height*4)}, nil
}

func frameOrNone(f *Frame) Frame {
	if f == nil {
		return Frame{}
	}
	return *f
}

// clientLogin exchanges versions and authenticates.
func clientLogin(conn net.Conn, password []byte) error {
	b := make([]byte, len(protocolVersion))
	if _, err := io.ReadFull(conn, b); err != nil {
		return err
	}
	if _, err := conn.Write([]byte(protocolVersion)); err != nil {
		return err
	}
	types := make([]byte, 2)
	if _, err := io.ReadFull(conn, types); err != nil || types[0] != 1 || types[1] != securityVNCAuth {
		return firstError(err, ErrSecurityType)
	}
	challenge := make([]byte, challengeBytes)
	if _, err := conn.Write([]byte{securityVNCAuth}); err != nil {
		return err
	}
	if _, err := io.ReadFull(conn, challenge); err != nil {
		return err
	}
	if _, err := conn.Write(clientResponse(challenge, password)); err != nil {
		return err
	}
	return clientResult(conn)
}

// clientResult reads SecurityResult.
func clientResult(conn net.Conn) error {
	word := make([]byte, 4)
	if _, err := io.ReadFull(conn, word); err != nil {
		return err
	}
	if binary.BigEndian.Uint32(word) != securityResultOK {
		return ErrAuthFailed
	}
	return nil
}

// clientInit sends a shared ClientInit and reads ServerInit.
func clientInit(conn net.Conn) (ProbeResult, error) {
	if _, err := conn.Write([]byte{1}); err != nil {
		return ProbeResult{}, err
	}
	b := make([]byte, 24)
	if _, err := io.ReadFull(conn, b); err != nil {
		return ProbeResult{}, err
	}
	n := binary.BigEndian.Uint32(b[20:])
	if n > 1024 {
		return ProbeResult{}, ErrTooLarge
	}
	name := make([]byte, n)
	_, err := io.ReadFull(conn, name)
	return ProbeResult{Width: int(binary.BigEndian.Uint16(b)), Height: int(binary.BigEndian.Uint16(b[2:])),
		Name: string(name)}, err
}

// clientFullUpdate requests the whole screen and reads the update,
// counting its pixel bytes (native format: four a pixel), and placing them in
// `into` when it is given.
func clientFullUpdate(conn net.Conn, w, h int, into *Frame) (int, error) {
	req := []byte{msgUpdateRequest, 0, 0, 0, 0, 0, 0, 0, 0, 0}
	binary.BigEndian.PutUint16(req[6:], wire16(w))
	binary.BigEndian.PutUint16(req[8:], wire16(h))
	if _, err := conn.Write(req); err != nil {
		return 0, err
	}
	head := make([]byte, 4)
	if _, err := io.ReadFull(conn, head); err != nil {
		return 0, err
	}
	total := 0
	for i := 0; i < int(binary.BigEndian.Uint16(head[2:])); i++ {
		r := make([]byte, 12)
		if _, err := io.ReadFull(conn, r); err != nil {
			return total, err
		}
		rect := rectOfHeader(r)
		n := rect.W * rect.H * 4
		if err := readRect(conn, rect, n, into); err != nil {
			return total, err
		}
		total += n
	}
	return total, nil
}

// rectOfHeader is the rectangle of an update rectangle's 12-byte header.
func rectOfHeader(r []byte) Rect {
	return Rect{X: int(binary.BigEndian.Uint16(r)), Y: int(binary.BigEndian.Uint16(r[2:])),
		W: int(binary.BigEndian.Uint16(r[4:])), H: int(binary.BigEndian.Uint16(r[6:]))}
}

// readRect reads a rectangle's n pixel bytes, into the frame when one is kept.
func readRect(conn net.Conn, rect Rect, n int, into *Frame) error {
	if into == nil {
		_, err := io.CopyN(io.Discard, conn, int64(n))
		return err
	}
	pix := make([]byte, n)
	if _, err := io.ReadFull(conn, pix); err != nil {
		return err
	}
	return placeRect(into, rect, pix)
}

// InputEvent is one thing a scripted viewer does: a key (Key set) or the
// pointer at (X, Y) with Buttons down.
type InputEvent struct {
	Key     bool
	Keysym  uint32
	Down    bool
	X, Y    int
	Buttons uint8
}

// Interact logs in to `addr` as a viewer and sends the events, a few
// milliseconds apart: the instrument that drives the board's desktop from
// afar (plan E4.4).
func Interact(addr string, password []byte, within time.Duration, events []InputEvent) error {
	conn, err := net.DialTimeout("tcp", addr, within)
	if err != nil {
		return err
	}
	defer func() { _ = conn.Close() }()
	if err := conn.SetDeadline(time.Now().Add(within)); err != nil {
		return err
	}
	if err := clientLogin(conn, password); err != nil {
		return err
	}
	if _, err := clientInit(conn); err != nil {
		return err
	}
	for _, e := range events {
		if _, err := conn.Write(inputMessage(e)); err != nil {
			return err
		}
		time.Sleep(15 * time.Millisecond)
	}
	return nil
}
