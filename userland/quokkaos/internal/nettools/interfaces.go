// Package nettools is QuokkaOS's ifconfig, route, netstat, arp and ping,
// written here in the manner of net-tools and iputils: the same commands,
// options and output a Linux user expects. What the kernel knows is read
// through System; ping talks through Pinger. Both are ports, so every tool
// is tested without a network.
package nettools

import (
	"context"
	"io"
	"net/netip"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// Tool is one command.
type Tool interface {
	// Run executes the command with its arguments (without its name) and
	// returns its exit status.
	Run(ctx context.Context, args []string, out, errOut io.Writer) int
}

// System is what the kernel says about the network.
type System interface {
	Links() ([]netinfo.Link, error)
	Addrs() ([]netinfo.Addr, error)
	Routes() ([]netinfo.Route, error)
	DevStats() (map[string]netinfo.DevStats, error)
	Arp() ([]netinfo.ArpEntry, error)
	// Sockets is one /proc/net table: tcp, tcp6, udp or udp6.
	Sockets(proto string) ([]netinfo.Socket, error)
	// SocketOwners is who holds each socket, by inode number. A socket no
	// process may be seen holding is simply absent.
	SocketOwners() (map[uint64]netinfo.Process, error)
}

// Changer changes the network. The kernel decides who may (CAP_NET_ADMIN)
// and says why it refuses.
type Changer interface {
	// SetAddr gives the interface its IPv4 address, replacing the one it has.
	SetAddr(index int, p netip.Prefix) error
	// DelAddr takes the address away.
	DelAddr(index int, p netip.Prefix) error
	// AddRoute adds a route; the default route is 0.0.0.0/0.
	AddRoute(r netinfo.Route) error
	// DelRoute removes one.
	DelRoute(r netinfo.Route) error
}

// Pinger sends echo requests.
type Pinger interface {
	// Open makes an echo socket of one family (IPv4 or IPv6).
	Open(family Family) (EchoConn, error)
	// Resolve is a host's address, from a literal or by name, of the family
	// asked for; AnyFamily takes the first the name has.
	Resolve(ctx context.Context, host string, family Family) (netip.Addr, error)
}

// EchoConn is an open echo socket, ICMP or ICMPv6. The kernel writes the identifier and
// the checksum of what is sent.
type EchoConn interface {
	// Send sends an ICMP echo request, header first, to dst.
	Send(dst netip.Addr, msg []byte) error
	// Receive waits up to wait for an echo reply; ErrNoReply when none came.
	Receive(wait time.Duration) (EchoReply, error)
	Close() error
}

// Clock is time, injectable for tests.
type Clock interface {
	Now() time.Time
	// Sleep waits d, or until ctx ends.
	Sleep(ctx context.Context, d time.Duration)
}
