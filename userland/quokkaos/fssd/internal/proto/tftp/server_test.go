package tftp

import (
	"bytes"
	"context"
	"encoding/binary"
	"net"
	"os"
	"path/filepath"
	"strconv"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// fastConfig retransmits quickly so loss tests finish fast.
func fastConfig() Config {
	return Config{Timeout: 50 * time.Millisecond, Retries: 3}
}

func checkData(t *testing.T, r result, want []byte) {
	t.Helper()
	if r.errCode != -1 {
		t.Fatalf("transfer ended in ERROR %d %q", r.errCode, r.errMsg)
	}
	if !bytes.Equal(r.data, want) {
		t.Fatalf("got %d bytes, want %d (content differs: %v)", len(r.data), len(want), len(r.data) == len(want))
	}
}

func TestOctetMultiBlock(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "boot/Image", randomBytes(1300))
	c := newClient(t, startServer(t, Config{}, dir))
	r := c.get("/boot/Image", "octet", behaviour{})
	checkData(t, r, want)
	if r.packets != 3 || r.oack != nil {
		t.Fatalf("packets=%d oack=%v; want 3 DATA, no OACK", r.packets, r.oack)
	}
}

func TestExactMultipleSendsEmptyLastBlock(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(1024))
	r := newClient(t, startServer(t, Config{}, dir)).get("f", "OCTET", behaviour{})
	checkData(t, r, want)
	if r.packets != 3 {
		t.Fatalf("packets=%d; want 3 (two full blocks and an empty one)", r.packets)
	}
}

func TestEmptyFile(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "empty", nil)
	r := newClient(t, startServer(t, Config{}, dir)).get("empty", "octet", behaviour{})
	checkData(t, r, []byte{})
	if r.packets != 1 {
		t.Fatalf("packets=%d; want 1", r.packets)
	}
}

func TestOACKBlksizeTsizeTimeout(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "kernel", randomBytes(5000))
	c := newClient(t, startServer(t, Config{}, dir))
	r := c.get("kernel", "octet", behaviour{}, "blksize", "1468", "tsize", "0", "timeout", "3", "unknown", "x")
	checkData(t, r, want)
	wantOACK := map[string]string{"blksize": "1468", "tsize": "5000", "timeout": "3"}
	if len(r.oack) != len(wantOACK) {
		t.Fatalf("oack=%v; want %v", r.oack, wantOACK)
	}
	for k, v := range wantOACK {
		if r.oack[k] != v {
			t.Fatalf("oack=%v; want %v", r.oack, wantOACK)
		}
	}
	if r.packets != 4 {
		t.Fatalf("packets=%d; want 4 at 1468", r.packets)
	}
}

func TestBlksizeClampedToConfig(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(20000))
	r := newClient(t, startServer(t, Config{}, dir)).get("f", "octet", behaviour{}, "blksize", "8192")
	checkData(t, r, want)
	if r.oack["blksize"] != "1468" {
		t.Fatalf("blksize=%s; want 1468 (the default cap)", r.oack["blksize"])
	}
	r = newClient(t, startServer(t, Config{MaxBlockSize: 65464}, dir)).get("f", "octet", behaviour{}, "blksize", "8192")
	checkData(t, r, want)
	if r.oack["blksize"] != "8192" {
		t.Fatalf("blksize=%s; want 8192 when the config allows it", r.oack["blksize"])
	}
}

func TestWindowsize4(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(512*21+7))
	r := newClient(t, startServer(t, Config{}, dir)).get("f", "octet", behaviour{}, "windowsize", "4")
	checkData(t, r, want)
	if r.oack["windowsize"] != "4" || r.dups != 0 || r.packets != 22 {
		t.Fatalf("oack=%v dups=%d packets=%d", r.oack, r.dups, r.packets)
	}
}

func TestBlockNumberRollover(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "big", randomBytes(8*65536+3)) // 65537 blocks: wire 65535, 0, 1
	addr := startServer(t, Config{}, dir)
	for _, w := range []string{"1", "16"} {
		r := newClient(t, addr).get("big", "octet", behaviour{}, "blksize", "8", "windowsize", w)
		checkData(t, r, want)
		if r.packets != 65537 || r.dups != 0 {
			t.Fatalf("window %s: packets=%d dups=%d; want 65537, 0", w, r.packets, r.dups)
		}
	}
}

func TestRetransmitWhenAckDropped(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(512*5))
	r := newClient(t, startServer(t, fastConfig(), dir)).get("f", "octet", behaviour{dropAckOf: 2})
	checkData(t, r, want)
	if r.dups < 1 {
		t.Fatal("block 2 was not sent again after its ACK was lost")
	}
}

func TestRetransmitWindowWhenAckDropped(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(512*12))
	r := newClient(t, startServer(t, fastConfig(), dir)).get("f", "octet", behaviour{dropAckOf: 8}, "windowsize", "4")
	checkData(t, r, want)
	if r.dups < 4 {
		t.Fatalf("dups=%d; want the whole window (4) again", r.dups)
	}
}

func TestDuplicateAckNoSorcerersApprentice(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(512*40+1))
	c := newClient(t, startServer(t, Config{Timeout: 2 * time.Second}, dir))
	r := c.get("f", "octet", behaviour{doubleAcks: true})
	checkData(t, r, want)
	if r.dups != 0 || r.packets != 41 {
		t.Fatalf("dups=%d packets=%d: a duplicate ACK made the server send a block again", r.dups, r.packets)
	}
	if extra := c.recvAll(200 * time.Millisecond); len(extra) != 0 {
		t.Fatalf("%d packets after the transfer ended", len(extra))
	}
}

func TestPartialWindowAckResendsFromNext(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(8*10))
	c := newClient(t, startServer(t, Config{Timeout: 2 * time.Second}, dir))
	c.sendTo(rrq("f", "octet", "blksize", "8", "windowsize", "4"), c.server)
	if opcodeOf(c.fromServer()) != opOACK {
		t.Fatal("no OACK")
	}
	c.ack(0)
	for range 4 {
		c.fromServer()
	}
	c.ack(2)
	var got []uint16
	for range 4 {
		got = append(got, blockOf(c.fromServer()))
	}
	if !equalBlocks(got, []uint16{3, 4, 5, 6}) {
		t.Fatalf("after ACK 2 got blocks %v; want 3 4 5 6", got)
	}
}

func blockOf(pkt []byte) uint16 { return binary.BigEndian.Uint16(pkt[2:]) }

func equalBlocks(a, b []uint16) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if a[i] != b[i] {
			return false
		}
	}
	return true
}

func TestWRQRefused(t *testing.T) {
	dir, root := bootShare(t)
	c := newClient(t, startServer(t, Config{}, dir))
	c.sendTo(requestPacket(opWRQ, "new.bin", "octet"), c.server)
	if code := errorOf(c.fromServer()); code != int(codeAccess) {
		t.Fatalf("WRQ answered %d; want ERROR 2", code)
	}
	if _, err := os.Stat(filepath.Join(root, "new.bin")); err == nil {
		t.Fatal("WRQ created a file")
	}
}

func TestMissingFile(t *testing.T) {
	dir, _ := bootShare(t)
	r := newClient(t, startServer(t, Config{}, dir)).get("nope", "octet", behaviour{})
	if r.errCode != int(codeNotFound) {
		t.Fatalf("errCode=%d; want 1", r.errCode)
	}
}

func TestDirectoryIsNotAFile(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "d/x", []byte("x"))
	r := newClient(t, startServer(t, Config{}, dir)).get("d", "octet", behaviour{})
	if r.errCode != int(codeNotFound) {
		t.Fatalf("errCode=%d; want 1", r.errCode)
	}
}

func TestNoBootShare(t *testing.T) {
	dir := &fakeDirectory{err: shares.ErrNoShare}
	r := newClient(t, startServer(t, Config{}, dir)).get("pxelinux.0", "octet", behaviour{})
	if r.errCode != int(codeAccess) {
		t.Fatalf("errCode=%d; want 2", r.errCode)
	}
}

func TestBootShareReadPerRequest(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", []byte("one"))
	addr := startServer(t, Config{}, dir)
	checkData(t, newClient(t, addr).get("f", "octet", behaviour{}), []byte("one"))
	other, otherRoot := bootShare(t)
	writeFile(t, otherRoot, "f", []byte("two"))
	dir.set(other.tree, nil)
	checkData(t, newClient(t, addr).get("f", "octet", behaviour{}), []byte("two"))
	dir.set(nil, shares.ErrNoShare)
	if r := newClient(t, addr).get("f", "octet", behaviour{}); r.errCode != int(codeAccess) {
		t.Fatalf("after the boot share was removed: errCode=%d", r.errCode)
	}
}

func TestNetascii(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "cfg", []byte("a\nb\rc\r\n"))
	r := newClient(t, startServer(t, Config{}, dir)).get("cfg", "netascii", behaviour{}, "tsize", "0", "blksize", "8")
	checkData(t, r, []byte("a\r\nb\r\x00c\r\x00\r\n"))
	if _, ok := r.oack["tsize"]; ok {
		t.Fatal("tsize answered for netascii")
	}
}

func TestUnsupportedMode(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", []byte("x"))
	r := newClient(t, startServer(t, Config{}, dir)).get("f", "mail", behaviour{})
	if r.errCode != int(codeIllegal) {
		t.Fatalf("errCode=%d; want 4", r.errCode)
	}
}

func TestUnknownOptionsOnlyMeansNoOACK(t *testing.T) {
	dir, root := bootShare(t)
	want := writeFile(t, root, "f", randomBytes(600))
	r := newClient(t, startServer(t, Config{}, dir)).get("f", "octet", behaviour{}, "multicast", "", "foo", "1")
	checkData(t, r, want)
	if r.oack != nil {
		t.Fatalf("oack=%v; want none", r.oack)
	}
}

func TestClientErrorEndsTransfer(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(512*4))
	c := newClient(t, startServer(t, fastConfig(), dir))
	c.sendTo(rrq("f", "octet"), c.server)
	c.fromServer()
	c.sendTo(encodeError(&protoError{0, "cancelled"}), c.tid)
	if extra := c.recvAll(300 * time.Millisecond); len(extra) != 0 {
		t.Fatalf("%d packets after the client's ERROR", len(extra))
	}
}

func TestGivesUpAfterRetries(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(512*4))
	c := newClient(t, startServer(t, Config{Timeout: 10 * time.Millisecond, Retries: 3}, dir))
	c.sendTo(rrq("f", "octet"), c.server)
	if pkts := c.recvAll(500 * time.Millisecond); len(pkts) != 4 {
		t.Fatalf("got %d packets; want the block and 3 retries", len(pkts))
	}
}

func TestServeReturnsWithTransfersInFlight(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "f", randomBytes(512*4))
	pc, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- New(Config{Timeout: time.Minute}, Deps{Directory: dir}).Serve(ctx, pc) }()
	c := newClient(t, pc.LocalAddr().(*net.UDPAddr))
	c.sendTo(rrq("f", "octet"), c.server)
	c.fromServer()
	cancel()
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("Serve = %v", err)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("Serve did not return with a transfer in flight")
	}
	if _, err := pc.WriteTo([]byte{0}, c.server); err == nil {
		t.Fatal("listening socket still open")
	}
}

func TestManyFilesConcurrently(t *testing.T) {
	dir, root := bootShare(t)
	files := map[string][]byte{}
	for i := range 6 {
		files["f"+strconv.Itoa(i)] = writeFile(t, root, "f"+strconv.Itoa(i), randomBytes(3000+i))
	}
	addr := startServer(t, Config{}, dir)
	t.Run("group", func(t *testing.T) {
		for name, want := range files {
			t.Run(name, func(t *testing.T) {
				t.Parallel()
				checkData(t, newClient(t, addr).get(name, "octet", behaviour{}, "blksize", "1024"), want)
			})
		}
	})
}
