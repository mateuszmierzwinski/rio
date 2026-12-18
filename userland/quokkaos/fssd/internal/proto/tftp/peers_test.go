package tftp

import (
	"net/netip"
	"testing"
	"time"
)

// A client that repeats its request while it waits (no answer reached it)
// gets one transfer, not one per copy: every DATA packet comes from a
// single TID.
func TestRepeatedRequestStartsOneTransfer(t *testing.T) {
	dir, root := bootShare(t)
	writeFile(t, root, "boot.img", randomBytes(4000))
	srv := startServer(t, Config{Timeout: 300 * time.Millisecond, Retries: 2}, dir)
	c := newClient(t, srv)
	for i := 0; i < 4; i++ {
		c.sendTo(rrq("boot.img", "octet"), srv)
	}
	tids := map[string]bool{}
	for {
		pkt, from := c.recv(time.Second)
		if pkt == nil {
			break
		}
		tids[from.String()] = true
	}
	if len(tids) != 1 {
		t.Fatalf("repeated requests started %d transfers; want 1", len(tids))
	}
}

func TestPeerSetClaimAndDrop(t *testing.T) {
	p := newPeerSet()
	ap := netip.MustParseAddrPort("10.0.0.1:1234")
	if !p.claim(ap) || p.claim(ap) {
		t.Fatal("second claim of a busy client must fail")
	}
	if !p.claim(netip.MustParseAddrPort("10.0.0.1:1235")) {
		t.Fatal("another port of the same address is another client")
	}
	p.drop(ap)
	if !p.claim(ap) {
		t.Fatal("claim after drop must succeed")
	}
}
