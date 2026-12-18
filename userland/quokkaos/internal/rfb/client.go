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
	conn, err := net.DialTimeout("tcp", addr, within)
	if err != nil {
		return ProbeResult{}, err
	}
	defer func() { _ = conn.Close() }()
	if err := conn.SetDeadline(time.Now().Add(within)); err != nil {
		return ProbeResult{}, err
	}
	if err := clientLogin(conn, password); err != nil {
		return ProbeResult{}, err
	}
	res, err := clientInit(conn)
	if err != nil {
		return res, err
	}
	res.UpdateBytes, err = clientFullUpdate(conn, res.Width, res.Height)
	return res, err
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
// counting its pixel bytes (native format: four a pixel).
func clientFullUpdate(conn net.Conn, w, h int) (int, error) {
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
		n := int(binary.BigEndian.Uint16(r[4:])) * int(binary.BigEndian.Uint16(r[6:])) * 4
		if _, err := io.CopyN(io.Discard, conn, int64(n)); err != nil {
			return total, err
		}
		total += n
	}
	return total, nil
}
