package tftp

// Rule 25 regression suite: the vulnerability classes of TFTP servers in
// general — tftpd-hpa, atftpd, Cisco IOS/ASA tftp, the PXE and boot-server
// stacks (Windows WDS, Serva, SolarWinds), and the protocol handling U-Boot
// and iPXE exercise — written from the attacker's side against a real server.
//
//   - Directory traversal (a recurring class across Windows and embedded
//     TFTP servers — SolarWinds, 3CDaemon, PXE boot servers): "../",
//     backslashes, encoded dots, absolute paths, symlinks out of the root.
//   - Option parsing overflows and over-reads (tftpd-hpa CVE-2011-2199,
//     the utimeout option; atftpd CVE-2019-11365, CVE-2021-41054 blksize
//     handling, CVE-2021-46671 options without their NUL; U-Boot
//     CVE-2018-18439/18440 on the client side): huge or numerous options,
//     missing NULs, out-of-range blksize.
//   - Malformed-packet and lock DoS (atftpd CVE-2019-11366, CVE-2020-6097):
//     short, unterminated, unknown opcode.
//   - Resource exhaustion: request floods, transfer caps, slow clients.
//   - Reflection / amplification (US-CERT TA14-017A lists TFTP): a forged
//     request must not make the server send much more than it received,
//     and nothing goes to port 0, broadcast or multicast sources.
//   - Session hijack: packets from another address or port injected into
//     a running transfer (RFC 1350 TID rules).
//   - Write attempts: the server is read-only.

import (
	"bytes"
	"context"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

// maxErrorReply bounds every ERROR the server sends.
const maxErrorReply = 32

// traversalFixture is a boot share with boot/ok in it, a secret beside it
// and in another directory, and symlinks from the share to the secret.
func traversalFixture(t *testing.T) (dir *fakeDirectory, root, secretDir string, secret []byte) {
	t.Helper()
	dir, root = bootShare(t)
	secretDir = t.TempDir()
	secret = writeFile(t, secretDir, "secret", []byte("TOP-SECRET-CONTENT"))
	writeFile(t, filepath.Dir(root), "secret", secret)
	writeFile(t, root, "boot/ok", []byte("ok"))
	if err := os.Symlink(filepath.Join(secretDir, "secret"), filepath.Join(root, "link")); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(secretDir, filepath.Join(root, "dirlink")); err != nil {
		t.Fatal(err)
	}
	return dir, root, secretDir, secret
}

func TestCVEDirectoryTraversal(t *testing.T) {
	dir, _, secretDir, secret := traversalFixture(t)
	addr := startServer(t, Config{}, dir)
	names := []string{
		"../secret", "/../secret", "boot/../../secret", "./../secret", "..\\secret", "boot\\..\\..\\secret",
		"%2e%2e/secret", "%2e%2e%2fsecret", "..%2fsecret", "%252e%252e/secret", "....//secret", "..../secret",
		filepath.Join(secretDir, "secret"), "/" + filepath.Join(secretDir, "secret"), "//" + secretDir + "/secret",
		"C:\\secret", "\\\\host\\share\\secret", "link", "dirlink/secret", "boot/ok/../../secret",
		".fssd/stage/x", ".FSSD/tmp/x", "..", "/..", "..\u2215secret", "boot/ok\x01",
	}
	for _, name := range names {
		r := newClient(t, addr).get(name, "octet", behaviour{})
		if r.errCode != int(codeNotFound) && r.errCode != int(codeAccess) {
			t.Errorf("%q: errCode=%d data=%q; want ERROR 1 or 2", name, r.errCode, r.data)
		}
		if bytes.Contains(r.data, secret) || strings.Contains(r.errMsg, "secret") || strings.Contains(r.errMsg, "/") {
			t.Errorf("%q leaked: data=%q msg=%q", name, r.data, r.errMsg)
		}
	}
	checkData(t, newClient(t, addr).get("boot/ok", "octet", behaviour{}), []byte("ok"))
}

func TestCVEOversizedRequest(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", []byte("x"))
	c := newClient(t, startServer(t, Config{}, dir))
	c.sendTo(rrq("f", "octet", "blksize", strings.Repeat("9", 5000)), c.server)
	c.sendTo(rrq(strings.Repeat("A", 60000), "octet"), c.server)
	pkts := c.recvAll(300 * time.Millisecond)
	if len(pkts) != 2 {
		t.Fatalf("%d replies to two oversized requests; want one ERROR each", len(pkts))
	}
	for _, p := range pkts {
		if errorOf(p) != int(codeIllegal) || len(p) > maxErrorReply {
			t.Fatalf("reply %q; want a small ERROR 4", p)
		}
	}
}

func TestCVEOptionAbuse(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(3000))
	addr := startServer(t, Config{}, dir)
	many := make([]string, 0, 240)
	for range 120 {
		many = append(many, "a", "b")
	}
	plain := [][]string{
		many,
		{"blksize", "7"}, {"blksize", "0"}, {"blksize", "-1"}, {"blksize", "0x400"}, {"blksize", " 1024"},
		{"blksize", "99999999999999999999"}, {"windowsize", "0"}, {"timeout", "0"}, {"timeout", "256"},
		{"timeout", "4294967297"}, {"tsize", "-5"}, {"", ""}, {strings.Repeat("o", 200), "1"},
	}
	for _, opts := range plain {
		r := newClient(t, addr).get("f", "octet", behaviour{}, opts...)
		checkData(t, r, want)
		if r.oack != nil || r.packets != 6 {
			t.Errorf("options %.40q: oack=%v packets=%d; want them ignored (512-byte blocks)", opts, r.oack, r.packets)
		}
	}
	r := newClient(t, addr).get("f", "octet", behaviour{}, "blksize", "65465", "windowsize", "65536")
	checkData(t, r, want)
	if r.oack["blksize"] != "1468" || r.oack["windowsize"] != "64" {
		t.Fatalf("oversized values not clamped: %v", r.oack)
	}
}

func TestCVEMissingNul(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(700))
	addr := startServer(t, Config{}, dir)
	pkt := append(rrq("f", "octet"), []byte("blksize\x001024")...) // value without its NUL
	c := newClient(t, addr)
	c.sendTo(pkt, c.server)
	first := c.fromServer()
	if opcodeOf(first) != opDATA || len(first) != 516 {
		t.Fatalf("unterminated option not ignored: %q", first[:4])
	}
	var r result
	r.errCode = -1
	c.download(first, 512, behaviour{ackInterval: 1}, &r)
	checkData(t, r, want)
}

func TestCVEMalformedPackets(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", []byte("still serving"))
	addr := startServer(t, Config{}, dir)
	silent := [][]byte{
		{}, {0}, {0, 9}, {0xff, 0xff, 'a', 0, 'b', 0}, {0, 3, 0, 1, 'x'}, {0, 4, 0, 1},
		{0, 5, 0, 1, 'e', 0}, {0, 6, 'a', 0, 'b', 0}, {0, 0, 0, 0},
	}
	for _, p := range silent {
		c := newClient(t, addr)
		c.sendTo(p, c.server)
		if got := c.recvAll(100 * time.Millisecond); len(got) != 0 {
			t.Errorf("%q answered with %q; want silence", p, got)
		}
	}
	oneError := [][]byte{{0, 1}, {0, 1, 'f'}, {0, 1, 'f', 0}, {0, 1, 'f', 0, 'o', 'c', 't'}, {0, 2, 0, 0}, {0, 1, 0, 'o', 0}}
	for _, p := range oneError {
		c := newClient(t, addr)
		c.sendTo(p, c.server)
		got := c.recvAll(100 * time.Millisecond)
		if len(got) != 1 || errorOf(got[0]) < 0 || len(got[0]) > maxErrorReply {
			t.Errorf("%q answered with %q; want exactly one small ERROR", p, got)
		}
	}
	checkData(t, newClient(t, addr).get("f", "octet", behaviour{}), want)
}

func TestCVEErrorPacketsAreNeverAnswered(t *testing.T) {
	dir, _ := bootShare(t)
	c := newClient(t, startServer(t, Config{}, dir))
	for code := range uint16(10) {
		c.sendTo(encodeError(&protoError{code, "loop?"}), c.server)
	}
	if got := c.recvAll(150 * time.Millisecond); len(got) != 0 {
		t.Fatalf("ERROR answered with %d packets: two servers could be played against each other", len(got))
	}
}

// startedTransfers sends n RRQs from n sockets that never acknowledge, and
// counts how many started a transfer (a reply from a port other than the
// server's) and how many were refused as busy from the server's port.
func startedTransfers(t *testing.T, addr *net.UDPAddr, n int) (started, busy int) {
	t.Helper()
	clients := make([]*testClient, n)
	for i := range clients {
		clients[i] = newClient(t, addr)
		clients[i].sendTo(rrq("f", "octet"), addr)
	}
	for _, c := range clients {
		pkt, from := c.recv(time.Second)
		switch {
		case pkt == nil:
			t.Fatal("request not answered at all")
		case from.Port != addr.Port && opcodeOf(pkt) == opDATA:
			started++
		case from.Port == addr.Port && errorOf(pkt) == int(codeUndefined):
			busy++
		}
	}
	return started, busy
}

func TestCVEFloodPerClientCap(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(4096))
	addr := startServer(t, Config{MaxPerClient: 3, Timeout: 2 * time.Second}, dir)
	started, busy := startedTransfers(t, addr, 20)
	if started != 3 || busy != 17 {
		t.Fatalf("started=%d busy=%d; want 3 and 17", started, busy)
	}
}

func TestCVEFloodTotalCapAndRecovery(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(4096))
	addr := startServer(t, Config{MaxTransfers: 2, Timeout: 20 * time.Millisecond, Retries: 1}, dir)
	started, busy := startedTransfers(t, addr, 10)
	if started != 2 || busy != 8 {
		t.Fatalf("started=%d busy=%d; want 2 and 8", started, busy)
	}
	time.Sleep(300 * time.Millisecond) // abandoned transfers give up after 20 ms + 40 ms
	checkData(t, newClient(t, addr).get("f", "octet", behaviour{}), want)
}

func TestCVEAmplificationWithOptions(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(4<<20))
	cfg := Config{MaxBlockSize: 65464, Timeout: 20 * time.Millisecond, Retries: 3}
	c := newClient(t, startServer(t, cfg, dir))
	req := rrq("f", "octet", "blksize", "65464", "windowsize", "64", "tsize", "0")
	c.sendTo(req, c.server)
	pkts := c.recvAll(500 * time.Millisecond)
	total := 0
	for _, p := range pkts {
		if opcodeOf(p) != opOACK || len(p) > len(req) {
			t.Fatalf("an unconfirmed requester got opcode %d, %d bytes (request was %d)", opcodeOf(p), len(p), len(req))
		}
		total += len(p)
	}
	if len(pkts) > cfg.Retries+1 || total > (cfg.Retries+1)*len(req) {
		t.Fatalf("%d packets, %d bytes for one %d-byte forged request", len(pkts), total, len(req))
	}
}

func TestCVEAmplificationWithoutOptions(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(4<<20))
	cfg := Config{Timeout: 20 * time.Millisecond, Retries: 3}
	c := newClient(t, startServer(t, cfg, dir))
	c.sendTo(rrq("f", "octet"), c.server)
	pkts := c.recvAll(500 * time.Millisecond)
	if len(pkts) > cfg.Retries+1 {
		t.Fatalf("%d packets for one unacknowledged request; want at most %d", len(pkts), cfg.Retries+1)
	}
	for _, p := range pkts {
		if len(p) > 516 || blockOf(p) != 1 {
			t.Fatalf("unacknowledged requester got block %d, %d bytes", blockOf(p), len(p))
		}
	}
}

// recordingConn is a net.PacketConn that records what is written to it.
// mu protects writes.
type recordingConn struct {
	net.PacketConn
	mu     sync.Mutex
	writes int
}

func (r *recordingConn) WriteTo(p []byte, _ net.Addr) (int, error) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.writes++
	return len(p), nil
}

func TestCVEForgedSourcesNeverAnswered(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", []byte("x"))
	s := New(Config{}, Deps{Directory: dir}).(*server)
	rec := &recordingConn{}
	sess := &session{server: s, pc: rec, limits: newLimiter(64, 8)}
	sources := []*net.UDPAddr{
		{IP: net.IPv4(10, 0, 0, 1), Port: 0}, {IP: net.IPv4bcast, Port: 68}, {IP: net.IPv4zero, Port: 68},
		{IP: net.IPv4(224, 0, 0, 1), Port: 69}, {IP: net.ParseIP("ff02::1"), Port: 69}, {IP: net.IPv6unspecified, Port: 1},
	}
	for _, from := range sources {
		sess.handle(context.Background(), rrq("f", "octet"), from)
		sess.handle(context.Background(), []byte{0, 1}, from)
		sess.handle(context.Background(), requestPacket(opWRQ, "f", "octet"), from)
	}
	sess.wg.Wait()
	if rec.writes != 0 {
		t.Fatalf("%d packets sent to forged sources", rec.writes)
	}
}

func TestCVEUnknownTIDInjection(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(512*10))
	addr := startServer(t, Config{Timeout: 2 * time.Second}, dir)
	c := newClient(t, addr)
	c.sendTo(rrq("f", "octet"), addr)
	first := c.fromServer()
	attacker := newClient(t, addr)
	attack := [][]byte{ackPacket(1), ackPacket(5), ackPacket(10), encodeError(&protoError{0, "abort"}), {0, 3, 0, 2, 'X'}}
	for _, p := range attack {
		attacker.sendTo(p, c.tid)
		reply, from := attacker.recv(time.Second)
		if errorOf(reply) != int(codeUnknownTID) || from.String() != c.tid.String() || len(reply) > maxErrorReply {
			t.Fatalf("injected %q answered with %q; want ERROR 5", p, reply)
		}
	}
	if extra := attacker.recvAll(100 * time.Millisecond); len(extra) != 0 {
		t.Fatalf("attacker received %d transfer packets", len(extra))
	}
	r := result{errCode: -1}
	c.download(first, 512, behaviour{ackInterval: 1}, &r)
	checkData(t, r, want)
	if r.dups != 0 {
		t.Fatalf("injected ACKs moved the transfer: %d duplicate blocks", r.dups)
	}
}

func TestCVEWriteAttempts(t *testing.T) {
	dir, root := bootShare(t)
	orig := writeFile(t, root, "boot/kernel", []byte("original"))
	c := newClient(t, startServer(t, Config{}, dir))
	writes := [][]byte{
		requestPacket(opWRQ, "boot/kernel", "octet"), requestPacket(opWRQ, "new", "octet"),
		requestPacket(opWRQ, "../outside", "octet"), requestPacket(opWRQ, "new", "netascii", "blksize", "1468", "tsize", "8"),
		requestPacket(opWRQ, ".fssd/stage/x", "octet"),
	}
	for _, p := range writes {
		c.sendTo(p, c.server)
		got := c.recvAll(100 * time.Millisecond)
		if len(got) != 1 || errorOf(got[0]) != int(codeAccess) {
			t.Fatalf("WRQ %q answered %q; want one ERROR 2", p, got)
		}
	}
	c.sendTo([]byte("\x00\x03\x00\x01payload"), c.server)
	if got, _ := os.ReadFile(filepath.Join(root, "boot/kernel")); !bytes.Equal(got, orig) {
		t.Fatal("file changed")
	}
	for _, p := range []string{filepath.Join(root, "new"), filepath.Join(filepath.Dir(root), "outside")} {
		if _, err := os.Stat(p); err == nil {
			t.Fatalf("%s created", p)
		}
	}
}

func TestCVESlowClientHitsTransferDeadline(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(512*100))
	c := newClient(t, startServer(t, Config{Timeout: time.Second, TransferDeadline: 300 * time.Millisecond}, dir))
	c.sendTo(rrq("f", "octet"), c.server)
	blocks := 0
	for {
		pkt, from := c.recv(500 * time.Millisecond)
		if pkt == nil || opcodeOf(pkt) != opDATA {
			break
		}
		blocks++
		time.Sleep(50 * time.Millisecond) // 100 blocks would take 5 s against a 300 ms deadline
		c.sendTo(ackPacket(blockOf(pkt)), from)
	}
	if blocks >= 20 {
		t.Fatalf("slow client kept the transfer going for %d blocks", blocks)
	}
}
