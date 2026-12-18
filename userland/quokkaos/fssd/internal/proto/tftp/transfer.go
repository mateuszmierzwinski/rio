package tftp

import (
	"errors"
	"io"
	"net"
	"net/netip"
	"time"
)

// transfer is one read request served from its own socket (its TID).
//
// Blocks are numbered absolutely from 1 (acked, sent and last never wrap);
// the wire carries the low 16 bits, so a file of more than 65535 blocks
// rolls over to 0 as U-Boot and current clients expect. Up to p.window
// blocks are in flight; lock-step is window 1.
type transfer struct {
	conn    net.PacketConn
	peer    netip.AddrPort
	to      net.Addr
	file    io.Closer
	src     io.Reader
	p       params
	retries int
	win     *window
	recv    []byte
	acked   uint64 // last block the peer acknowledged
	sent    uint64 // last block read and sent
	last    uint64 // the final block, once eof
	eof     bool
}

// run negotiates (when the client asked for options) and streams the file.
func (t *transfer) run() error {
	if t.p.accepted != 0 {
		if err := t.offer(); err != nil {
			return t.fail(err)
		}
	}
	return t.fail(t.stream())
}

// close releases the socket and the file.
func (t *transfer) close() {
	_ = t.conn.Close()
	_ = t.file.Close()
}

// abort closes the socket, unblocking a read in progress.
func (t *transfer) abort() {
	_ = t.conn.Close()
}

// fail tells the peer why the transfer stopped, when the reason is one the
// peer is told about (a timeout or the peer's own ERROR is not).
func (t *transfer) fail(err error) error {
	var pe *protoError
	if errors.As(err, &pe) {
		_ = t.send(encodeError(pe))
	}
	return err
}

// send writes one packet to the peer.
func (t *transfer) send(pkt []byte) error {
	_, err := t.conn.WriteTo(pkt, t.to)
	return err
}

// offer sends the OACK (RFC 2347) and waits for its ACK of block 0, sending
// it again on each timeout. No DATA leaves before the client has answered
// from its address, so a forged request draws only OACKs no larger than it.
func (t *transfer) offer() error {
	oack := encodeOACK(oackOptions(t.p))
	for attempt := 0; ; attempt++ {
		if err := t.send(oack); err != nil {
			return err
		}
		err := t.awaitBlockZero(time.Now().Add(backoff(t.p.timeout, attempt)))
		if !errors.Is(err, errTimeout) || attempt >= t.retries {
			return err
		}
	}
}

// awaitBlockZero waits until deadline for the ACK of the OACK.
func (t *transfer) awaitBlockZero(deadline time.Time) error {
	for {
		block, err := t.nextAck(deadline)
		if err != nil || block == 0 {
			return err
		}
	}
}

// stream sends the file a window at a time until its last block is
// acknowledged. A timeout sends every unacknowledged block again, with a
// longer wait each time; progress resets the count.
func (t *transfer) stream() error {
	for attempt := 0; !t.complete(); {
		if err := t.sendNew(); err != nil {
			return err
		}
		err := t.awaitProgress(time.Now().Add(backoff(t.p.timeout, attempt)))
		switch {
		case err == nil:
			attempt = 0
		case errors.Is(err, errTimeout) && attempt < t.retries:
			attempt++
			err = t.resend(t.acked + 1)
		}
		if err != nil {
			return err
		}
	}
	return nil
}

// complete reports whether the last block has been acknowledged.
func (t *transfer) complete() bool {
	return t.eof && t.acked == t.last
}

// sendNew reads and sends blocks until the window is full or the file ends.
func (t *transfer) sendNew() error {
	for !t.eof && t.sent < t.acked+uint64(t.p.window) { // #nosec G115 -- window is at least 1 (fitWindow) and at most MaxWindowSize
		pkt, err := t.readBlock(t.sent + 1)
		if err != nil {
			return err
		}
		t.sent++
		if err := t.send(pkt); err != nil {
			return err
		}
	}
	return nil
}

// readBlock reads block abs into its window slot and frames it as DATA. A
// block shorter than the block size — empty when the file is an exact
// multiple of it — is the last one.
func (t *transfer) readBlock(abs uint64) ([]byte, error) {
	pkt := t.win.buffer(abs)
	n, err := io.ReadFull(t.src, pkt[dataHeaderSize:])
	if err != nil && !errors.Is(err, io.EOF) && !errors.Is(err, io.ErrUnexpectedEOF) {
		return nil, errServer
	}
	if n < len(pkt)-dataHeaderSize {
		t.eof, t.last = true, abs
	}
	putDataHeader(pkt, uint16(abs)) // #nosec G115 -- the wire block number is abs modulo 2^16 (RFC 1350 rollover)
	pkt = pkt[:dataHeaderSize+n]
	t.win.keep(abs, pkt)
	return pkt, nil
}

// awaitProgress waits until deadline for an ACK that moves the transfer on.
// A duplicate or stale ACK is ignored and sends nothing — answering a
// duplicate ACK with the block again is the Sorcerer's Apprentice bug
// (RFC 1123 §4.2.3.1), which doubles the traffic with every duplicate. An
// ACK short of the last block sent (windowed mode: the client saw a gap)
// sends the rest of the window again from the block after it.
func (t *transfer) awaitProgress(deadline time.Time) error {
	for {
		block, err := t.nextAck(deadline)
		if err != nil {
			return err
		}
		abs, ok := resolveAck(t.acked, t.sent, block)
		if !ok || abs == t.acked {
			continue
		}
		t.acked = abs
		if abs < t.sent {
			return t.resend(abs + 1)
		}
		return nil
	}
}

// resend sends blocks from..sent again from the window.
func (t *transfer) resend(from uint64) error {
	for abs := from; abs <= t.sent; abs++ {
		if err := t.send(t.win.packet(abs)); err != nil {
			return err
		}
	}
	return nil
}

// nextAck waits until deadline for an ACK from the peer and returns its
// block number. An ERROR from the peer ends the transfer; any other opcode
// is ignored.
func (t *transfer) nextAck(deadline time.Time) (uint16, error) {
	if err := t.conn.SetReadDeadline(deadline); err != nil {
		return 0, err
	}
	for {
		pkt, err := t.readPeer()
		if err != nil {
			return 0, err
		}
		if opcodeOf(pkt) == opERROR {
			return 0, errPeerAborted
		}
		if block, ok := parseAck(pkt); ok {
			return block, nil
		}
	}
}

// readPeer reads the next packet from the peer. A packet from any other
// address or port is answered with ERROR 5 (unknown transfer ID) and
// otherwise ignored (RFC 1350 §4): it cannot end, steer or inject into this
// transfer.
func (t *transfer) readPeer() ([]byte, error) {
	for {
		n, from, err := t.conn.ReadFrom(t.recv)
		if err != nil {
			return nil, readError(err)
		}
		ap, ok := addrPortOf(from)
		if ok && ap == t.peer {
			return t.recv[:n], nil
		}
		if ok && acceptableSource(ap) {
			_, _ = t.conn.WriteTo(encodeError(errUnknownTID), from)
		}
	}
}
