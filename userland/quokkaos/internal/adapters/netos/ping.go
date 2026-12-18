package netos

import (
	"context"
	"errors"
	"net"
	"net/netip"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

// Errors Resolve reports, worded as iputils words them.
var (
	// errNotIPv4 is -4 with a host that has no IPv4 address.
	errNotIPv4 = errors.New("address family for hostname not supported (no IPv4 address)")
	// errNotIPv6 is -6 with a host that has no IPv6 address.
	errNotIPv6 = errors.New("address family for hostname not supported (no IPv6 address)")
	// errUnknownHost is a name the resolver could not find.
	errUnknownHost = errors.New("name or service not known")
)

// replyBuffer is the largest ICMP message one frame carries; controlBuffer
// holds the one control message asked for (the TTL), with room to spare.
const (
	replyBuffer   = 1480
	controlBuffer = 64
)

// pinger opens ping sockets: socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP) and
// socket(AF_INET6, SOCK_DGRAM, IPPROTO_ICMPV6).
type pinger struct{}

// NewPinger is the real Pinger.
func NewPinger() nettools.Pinger { return pinger{} }

// Open makes a ping socket of the family and asks the kernel for each
// reply's TTL (hop limit). A kernel that refuses that still pings; the
// replies then carry no TTL.
func (pinger) Open(family nettools.Family) (nettools.EchoConn, error) {
	domain, proto, level, opt := syscall.AF_INET, syscall.IPPROTO_ICMP, syscall.IPPROTO_IP, syscall.IP_RECVTTL
	if family == nettools.IPv6 {
		domain, proto, level, opt = syscall.AF_INET6, syscall.IPPROTO_ICMPV6, syscall.IPPROTO_IPV6, syscall.IPV6_RECVHOPLIMIT
	}
	fd, err := syscall.Socket(domain, syscall.SOCK_DGRAM|syscall.SOCK_CLOEXEC, proto)
	if err != nil {
		return nil, err
	}
	_ = syscall.SetsockoptInt(fd, level, opt, 1)
	return &echoConn{fd: fd, v6: family == nettools.IPv6}, nil
}

// Resolve is a literal, or a name's first address of the family asked for
// (any family: the resolver's first).
func (pinger) Resolve(ctx context.Context, host string, family nettools.Family) (netip.Addr, error) {
	if a, err := netip.ParseAddr(host); err == nil {
		return literalOfFamily(a.Unmap(), family)
	}
	addrs, err := net.DefaultResolver.LookupNetIP(ctx, lookupNetwork(family), host)
	if err != nil || len(addrs) == 0 {
		return netip.Addr{}, errUnknownHost
	}
	return addrs[0].Unmap(), nil
}

// echoConn is an open ping socket.
type echoConn struct {
	fd int
	v6 bool
}

func (c *echoConn) Send(dst netip.Addr, msg []byte) error {
	return syscall.Sendto(c.fd, msg, 0, sockaddrOf(dst))
}

// Receive waits up to wait (SO_RCVTIMEO) for a reply; a timeout or a
// signal is ErrNoReply, so the caller looks at ^C and its deadline again.
func (c *echoConn) Receive(wait time.Duration) (nettools.EchoReply, error) {
	tv := syscall.NsecToTimeval(max(wait, time.Millisecond).Nanoseconds())
	if err := syscall.SetsockoptTimeval(c.fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &tv); err != nil {
		return nettools.EchoReply{}, err
	}
	buf, oob := make([]byte, replyBuffer), make([]byte, controlBuffer)
	n, oobn, _, from, err := syscall.Recvmsg(c.fd, buf, oob, 0)
	if errors.Is(err, syscall.EAGAIN) || errors.Is(err, syscall.EINTR) {
		return nettools.EchoReply{}, nettools.ErrNoReply
	}
	if err != nil {
		return nettools.EchoReply{}, err
	}
	sender, ok := addrOf(from)
	if !ok {
		return nettools.EchoReply{}, nettools.ErrNoReply
	}
	return nettools.EchoReply{From: sender, Msg: buf[:n], TTL: ttlOf(oob[:oobn])}, nil
}

func (c *echoConn) Close() error { return syscall.Close(c.fd) }
