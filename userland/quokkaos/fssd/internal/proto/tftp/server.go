package tftp

import (
	"context"
	"errors"
	"io"
	"log/slog"
	"net"
	"net/netip"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// server is the configured TFTP server; each Serve call is a session.
type server struct {
	cfg    Config
	dir    shares.Directory
	log    *slog.Logger
	opener socketOpener
}

// New is a TFTP server with cfg's limits (defaults filled in), serving the
// boot share deps.Directory names at the time of each request.
func New(cfg Config, deps Deps) Server {
	return &server{cfg: withDefaults(cfg), dir: deps.Directory, log: loggerOf(deps.Log), opener: udpOpener{}}
}

// session is one Serve call: its socket, its transfers and their caps.
type session struct {
	*server
	pc     net.PacketConn
	limits admitter
	peers  *peerSet
	wg     sync.WaitGroup
}

// Serve answers requests on pc until ctx ends or pc fails.
//
// Goroutines: a context.AfterFunc closes pc when ctx ends, which is what
// unblocks the read loop; each admitted request runs in a transfer
// goroutine counted by the session's WaitGroup, which Serve waits for
// before it returns. Every transfer's context derives from ctx, so ending
// ctx ends them all.
func (s *server) Serve(parent context.Context, pc net.PacketConn) error {
	ctx, cancel := context.WithCancel(parent)
	sess := &session{server: s, pc: pc, limits: newLimiter(s.cfg.MaxTransfers, s.cfg.MaxPerClient),
		peers: newPeerSet()}
	context.AfterFunc(ctx, func() { _ = pc.Close() })
	err := sess.readLoop(ctx)
	cancel()
	_ = pc.Close()
	sess.wg.Wait()
	if parent.Err() != nil {
		return nil
	}
	return err
}

// readLoop reads request datagrams until pc is closed or fails. One byte
// more than MaxRequestSize is read, so an oversized datagram is seen as such
// rather than as a truncated request.
func (s *session) readLoop(ctx context.Context) error {
	buf := make([]byte, s.cfg.MaxRequestSize+1)
	for {
		n, from, err := s.pc.ReadFrom(buf)
		if err != nil {
			if ctx.Err() != nil || errors.Is(err, net.ErrClosed) {
				return nil
			}
			return err
		}
		s.handle(ctx, buf[:n], from)
	}
}

// handle answers one datagram on the listening socket: at most one small
// ERROR for a bad request, a transfer for a good one, nothing for a packet
// that is not a request or comes from a source that must not be answered.
func (s *session) handle(ctx context.Context, pkt []byte, from net.Addr) {
	ap, ok := addrPortOf(from)
	if !ok || !acceptableSource(ap) {
		return
	}
	req, err := s.admitRequest(pkt)
	if errors.Is(err, errIgnore) {
		return
	}
	if err != nil {
		s.refuse(from, asProtoError(err))
		return
	}
	if !s.peers.claim(ap) {
		return // the same client asking again: its transfer is running
	}
	if !s.limits.admit(ap.Addr()) {
		s.peers.drop(ap)
		s.refuse(from, errBusy)
		return
	}
	s.wg.Add(1)
	go s.serveTransfer(ctx, req, from, ap)
}

// admitRequest decodes a datagram and checks it is a read this server
// serves: not oversized, not a write, in a supported mode.
func (s *session) admitRequest(pkt []byte) (request, error) {
	if len(pkt) > s.cfg.MaxRequestSize {
		if opcodeOf(pkt) != opRRQ && opcodeOf(pkt) != opWRQ {
			return request{}, errIgnore
		}
		return request{}, errMalformed
	}
	req, err := parseRequest(pkt)
	switch {
	case err != nil:
		return request{}, err
	case req.opcode == opWRQ:
		return request{}, errReadOnly
	case req.mode != modeOctet && req.mode != modeNetascii:
		return request{}, errBadMode
	}
	return req, nil
}

// refuse sends one ERROR from the listening socket.
func (s *session) refuse(to net.Addr, pe *protoError) {
	_, _ = s.pc.WriteTo(encodeError(pe), to)
}

// serveTransfer runs one admitted read request to its end and gives its
// slot back. It is the transfer goroutine Serve's WaitGroup counts; it ends
// when the transfer completes, fails, or its context (Serve's, bounded by
// TransferDeadline) ends — a context.AfterFunc closes the transfer socket
// then, which unblocks any read.
func (s *session) serveTransfer(ctx context.Context, req request, peer net.Addr, ap netip.AddrPort) {
	ip := ap.Addr()
	defer s.wg.Done()
	defer s.peers.drop(ap)
	defer s.limits.release(ip)
	ctx, cancel := context.WithTimeout(ctx, s.cfg.TransferDeadline)
	defer cancel()
	t, err := s.prepare(ctx, req, peer)
	if err != nil {
		s.refuse(peer, asProtoError(err))
		return
	}
	defer t.close()
	stop := context.AfterFunc(ctx, t.abort)
	defer stop()
	err = t.run()
	s.log.Debug("tftp transfer", "client", ip.String(), "file", req.filename, "result", outcome(err))
}

// prepare opens the requested file in the boot share and the transfer's
// own socket.
func (s *session) prepare(ctx context.Context, req request, peer net.Addr) (*transfer, error) {
	file, err := s.openFile(ctx, req.filename)
	if err != nil {
		return nil, err
	}
	t, err := s.newTransfer(ctx, req, peer, file)
	if err != nil {
		_ = file.Close()
		return nil, err
	}
	return t, nil
}

// openFile opens filename in the boot share as configured right now.
func (s *session) openFile(ctx context.Context, filename string) (fsys.ReadFile, error) {
	name, err := treeName(filename)
	if err != nil {
		return nil, err
	}
	tree, err := s.dir.Boot(ctx)
	if err != nil {
		return nil, treeError(err)
	}
	file, err := tree.Open(name)
	if err != nil {
		return nil, treeError(err)
	}
	return file, nil
}

// newTransfer negotiates the transfer's parameters and opens its socket.
func (s *session) newTransfer(ctx context.Context, req request, peer net.Addr, file fsys.ReadFile) (*transfer, error) {
	info, err := file.Stat()
	if err != nil {
		return nil, errServer
	}
	octet := req.mode == modeOctet
	p := negotiate(req.options, s.cfg, info.Size, octet)
	conn, err := s.opener.open(ctx, s.pc.LocalAddr())
	if err != nil {
		return nil, errServer
	}
	ap, _ := addrPortOf(peer)
	return &transfer{
		conn: conn, peer: ap, to: peer, file: file, src: sourceFor(file, octet),
		p: p, retries: s.cfg.Retries, win: newWindow(p.window, p.blockSize),
		recv: make([]byte, recvBufferSize),
	}, nil
}

// sourceFor is the byte stream a transfer sends: the file itself, or the
// file converted to netascii.
func sourceFor(file io.Reader, octet bool) io.Reader {
	if octet {
		return file
	}
	return newNetasciiReader(file)
}

// outcome is a transfer's result for the log.
func outcome(err error) string {
	if err == nil {
		return "complete"
	}
	return err.Error()
}
