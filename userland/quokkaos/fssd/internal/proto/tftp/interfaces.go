// Package tftp is fssd's own TFTP server (RFC 1350, with the option
// extensions of RFC 2347, 2348, 2349 and 7440): read-only, serving the one
// boot share to machines that network-boot — U-Boot's tftpboot, PXE and
// iPXE firmware, the Raspberry Pi bootloader.
//
// Every read request is served from a socket of its own (a new transfer ID),
// bound to the same local address as the listening socket. Nothing is ever
// written: a write request is refused before anything is opened.
package tftp

import (
	"context"
	"net"
	"net/netip"
)

// Server serves TFTP on a packet socket the caller opened.
//
// Serve returns when ctx ends — nil in that case — having closed pc and
// every transfer socket it opened, with every transfer goroutine finished.
// It returns the read error otherwise, after the same clean-up.
type Server interface {
	Serve(ctx context.Context, pc net.PacketConn) error
}

// socketOpener opens the socket one transfer runs on: same local IP as the
// listening socket, a port the kernel picks (the server's transfer ID).
type socketOpener interface {
	open(ctx context.Context, local net.Addr) (net.PacketConn, error)
}

// admitter bounds how many transfers run at once, in total and per client.
type admitter interface {
	// admit reserves a transfer slot for ip; false when a cap is reached.
	admit(ip netip.Addr) bool
	// release returns a slot admit gave out.
	release(ip netip.Addr)
}
