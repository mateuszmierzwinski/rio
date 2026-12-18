package tftp

import (
	"bytes"
	"context"
	"crypto/rand"
	"encoding/binary"
	"errors"
	"net"
	"os"
	"path/filepath"
	"strconv"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// clientTimeout is how long the test client waits for any one packet.
const clientTimeout = 3 * time.Second

// fakeDirectory is a shares.Directory whose boot share is a test's Tree.
// mu protects tree and err; boots counts Boot calls.
type fakeDirectory struct {
	mu    sync.Mutex
	tree  fsys.Tree
	err   error
	boots int
}

func (d *fakeDirectory) Shares(context.Context, auth.Principal, shares.Protocol) ([]shares.View, error) {
	return nil, shares.ErrNoShare
}

func (d *fakeDirectory) Open(context.Context, auth.Principal, shares.Protocol, string) (fsys.Tree, error) {
	return nil, shares.ErrNoShare
}

func (d *fakeDirectory) Boot(context.Context) (fsys.Tree, error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	d.boots++
	if d.err != nil {
		return nil, d.err
	}
	return d.tree, nil
}

func (d *fakeDirectory) set(tree fsys.Tree, err error) {
	d.mu.Lock()
	defer d.mu.Unlock()
	d.tree, d.err = tree, err
}

// bootShare is a read-only localfs Tree over a fresh temporary directory.
func bootShare(t *testing.T) (*fakeDirectory, string) {
	t.Helper()
	dir := t.TempDir()
	tree, err := localfs.New(dir, fsys.PermRead)
	if err != nil {
		t.Fatal(err)
	}
	return &fakeDirectory{tree: tree}, dir
}

// writeFile puts size random bytes (or content) at name under dir.
func writeFile(t *testing.T, dir, name string, content []byte) []byte {
	t.Helper()
	p := filepath.Join(dir, filepath.FromSlash(name))
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, content, 0o644); err != nil {
		t.Fatal(err)
	}
	return content
}

// randomBytes is n random bytes.
func randomBytes(n int) []byte {
	b := make([]byte, n)
	_, _ = rand.Read(b)
	return b
}

// startServer runs Serve on 127.0.0.1:0 until the test ends and checks it
// returns nil once cancelled.
func startServer(t *testing.T, cfg Config, dir shares.Directory) *net.UDPAddr {
	t.Helper()
	pc, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- New(cfg, Deps{Directory: dir}).Serve(ctx, pc) }()
	t.Cleanup(func() {
		cancel()
		if err := <-done; err != nil {
			t.Errorf("Serve = %v; want nil after cancel", err)
		}
	})
	return pc.LocalAddr().(*net.UDPAddr)
}

// testClient is a TFTP client written for the tests, so they can misbehave
// on purpose: drop ACKs, repeat them, ack part of a window.
type testClient struct {
	t      *testing.T
	conn   *net.UDPConn
	server *net.UDPAddr
	tid    *net.UDPAddr
}

func newClient(t *testing.T, server *net.UDPAddr) *testClient {
	t.Helper()
	conn, err := net.ListenUDP("udp", &net.UDPAddr{IP: net.IPv4(127, 0, 0, 1)})
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = conn.Close() })
	return &testClient{t: t, conn: conn, server: server}
}

// sendTo writes a raw datagram.
func (c *testClient) sendTo(pkt []byte, to *net.UDPAddr) {
	c.t.Helper()
	if _, err := c.conn.WriteToUDP(pkt, to); err != nil {
		c.t.Fatal(err)
	}
}

// recv reads one datagram within wait; nil on timeout.
func (c *testClient) recv(wait time.Duration) ([]byte, *net.UDPAddr) {
	buf := make([]byte, 70000)
	_ = c.conn.SetReadDeadline(time.Now().Add(wait))
	n, from, err := c.conn.ReadFromUDP(buf)
	if err != nil {
		var ne net.Error
		if errors.As(err, &ne) && ne.Timeout() {
			return nil, nil
		}
		c.t.Fatal(err)
	}
	return buf[:n], from
}

// recvAll collects every datagram until wait passes with none arriving.
func (c *testClient) recvAll(wait time.Duration) [][]byte {
	var pkts [][]byte
	for {
		pkt, _ := c.recv(wait)
		if pkt == nil {
			return pkts
		}
		pkts = append(pkts, pkt)
	}
}

// fromServer reads the next packet from the transfer, learning its TID
// from the first one and failing on a packet from anywhere else.
func (c *testClient) fromServer() []byte {
	c.t.Helper()
	pkt, from := c.recv(clientTimeout)
	if pkt == nil {
		c.t.Fatal("no packet from the server")
	}
	if c.tid == nil {
		c.tid = from
	} else if from.String() != c.tid.String() {
		c.t.Fatalf("packet from %v, transfer is %v", from, c.tid)
	}
	return pkt
}

// ack acknowledges a block on the transfer's TID.
func (c *testClient) ack(block uint16) { c.sendTo(ackPacket(block), c.tid) }

// requestPacket builds an RRQ/WRQ; opts are name, value pairs.
func requestPacket(op uint16, name, mode string, opts ...string) []byte {
	pkt := binary.BigEndian.AppendUint16(nil, op)
	for _, s := range append([]string{name, mode}, opts...) {
		pkt = append(append(pkt, s...), 0)
	}
	return pkt
}

func rrq(name, mode string, opts ...string) []byte { return requestPacket(opRRQ, name, mode, opts...) }

func ackPacket(block uint16) []byte {
	return binary.BigEndian.AppendUint16(binary.BigEndian.AppendUint16(nil, opACK), block)
}

// behaviour is how the test client misbehaves during a download.
type behaviour struct {
	dropAckOf   uint64 // absolute block whose first ACK is not sent (0: none)
	doubleAcks  bool   // send every ACK twice
	ackInterval int    // ACK every n blocks (the window); 0 → the OACK's windowsize
}

// result is what a download saw.
type result struct {
	data    []byte
	oack    map[string]string
	packets int // DATA packets received
	dups    int // DATA packets for a block already received
	errCode int // -1 when the transfer did not end in an ERROR
	errMsg  string
}

// get downloads name with opts, acknowledging per b.
func (c *testClient) get(name, mode string, b behaviour, opts ...string) result {
	c.t.Helper()
	c.sendTo(rrq(name, mode, opts...), c.server)
	r := result{errCode: -1}
	blk, win := 512, 1
	pkt := c.fromServer()
	if opcodeOf(pkt) == opOACK {
		r.oack = parseOACK(pkt[2:])
		blk, win = atoiOr(r.oack["blksize"], 512), atoiOr(r.oack["windowsize"], 1)
		c.ack(0)
		pkt = c.fromServer()
	}
	if b.ackInterval == 0 {
		b.ackInterval = win
	}
	c.download(pkt, blk, b, &r)
	return r
}

// downloadState is a download in progress.
type downloadState struct {
	buf      bytes.Buffer
	next     uint64
	inWindow int
	dropped  bool
}

// download runs the DATA/ACK exchange from its first packet.
func (c *testClient) download(pkt []byte, blk int, b behaviour, r *result) {
	s := &downloadState{next: 1}
	for ; ; pkt = c.fromServer() {
		if c.endedInError(pkt, r) {
			return
		}
		if s.accept(c, pkt, blk, b, r) {
			r.data = s.buf.Bytes()
			return
		}
	}
}

// endedInError records an ERROR into r; any opcode but DATA fails the test.
func (c *testClient) endedInError(pkt []byte, r *result) bool {
	switch opcodeOf(pkt) {
	case opDATA:
		return false
	case opERROR:
		r.errCode, r.errMsg = int(binary.BigEndian.Uint16(pkt[2:])), string(bytes.TrimRight(pkt[4:], "\x00"))
		return true
	}
	c.t.Fatalf("unexpected opcode %d", opcodeOf(pkt))
	return true
}

// accept takes one DATA packet, acknowledging per b; true once the last
// block is acknowledged.
func (s *downloadState) accept(c *testClient, pkt []byte, blk int, b behaviour, r *result) bool {
	r.packets++
	if binary.BigEndian.Uint16(pkt[2:]) != uint16(s.next) {
		r.dups++
		c.ackTwiceIf(uint16(s.next-1), b.doubleAcks)
		return false
	}
	s.buf.Write(pkt[4:])
	last := len(pkt)-4 < blk
	s.next, s.inWindow = s.next+1, s.inWindow+1
	if s.inWindow < b.ackInterval && !last {
		return false
	}
	s.inWindow = 0
	if b.dropAckOf == s.next-1 && !s.dropped {
		s.dropped = true
		return false
	}
	c.ackTwiceIf(uint16(s.next-1), b.doubleAcks)
	return last
}

func (c *testClient) ackTwiceIf(block uint16, twice bool) {
	c.ack(block)
	if twice {
		c.ack(block)
	}
}

// parseOACK reads an OACK's option pairs.
func parseOACK(b []byte) map[string]string {
	m := map[string]string{}
	f := splitNulFields(b, 64)
	for i := 0; i+1 < len(f); i += 2 {
		m[f[i]] = f[i+1]
	}
	return m
}

func atoiOr(s string, def int) int {
	if n, err := strconv.Atoi(s); err == nil {
		return n
	}
	return def
}

// errorOf is an ERROR packet's code; -1 if pkt is not an ERROR.
func errorOf(pkt []byte) int {
	if opcodeOf(pkt) != opERROR || len(pkt) < 4 {
		return -1
	}
	return int(binary.BigEndian.Uint16(pkt[2:]))
}
