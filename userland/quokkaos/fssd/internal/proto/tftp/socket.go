package tftp

import (
	"context"
	"net"
	"net/netip"
)

// udpOpener opens transfer sockets on the listening socket's local IP.
type udpOpener struct{}

// open binds a new UDP socket to local's IP and a kernel-chosen port — the
// server's transfer ID for one transfer (RFC 1350 §4).
func (udpOpener) open(ctx context.Context, local net.Addr) (net.PacketConn, error) {
	ap, ok := addrPortOf(local)
	if !ok {
		return nil, errServer
	}
	var lc net.ListenConfig
	return lc.ListenPacket(ctx, "udp", netip.AddrPortFrom(ap.Addr(), 0).String())
}
