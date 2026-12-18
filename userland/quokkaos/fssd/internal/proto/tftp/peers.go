package tftp

import (
	"net/netip"
	"sync"
)

// peerSet is the clients (address and port) with a transfer running.
//
// A client that hears nothing sends its request again from the same port
// (curl every few seconds, a boot ROM likewise). Each copy used to start
// another transfer of the same file to the same client — eight at once
// were seen on the board behind a firewall that dropped the data — so a
// request from a client already being served is a duplicate and is dropped.
type peerSet struct {
	mu     sync.Mutex // protects active
	active map[netip.AddrPort]struct{}
}

func newPeerSet() *peerSet {
	return &peerSet{active: make(map[netip.AddrPort]struct{})}
}

// claim marks ap as served; false when it already is (a duplicate request).
func (p *peerSet) claim(ap netip.AddrPort) bool {
	p.mu.Lock()
	defer p.mu.Unlock()
	if _, busy := p.active[ap]; busy {
		return false
	}
	p.active[ap] = struct{}{}
	return true
}

// drop ends ap's transfer.
func (p *peerSet) drop(ap netip.AddrPort) {
	p.mu.Lock()
	defer p.mu.Unlock()
	delete(p.active, ap)
}
