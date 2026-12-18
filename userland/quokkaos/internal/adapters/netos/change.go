package netos

import (
	"net/netip"
	"sync/atomic"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

// ackWait is how long a change waits for the kernel's answer; ackBuffer
// holds the answer (an error message with the request's header in it).
const (
	ackWait   = 2 * time.Second
	ackBuffer = 4096
)

// lastSeq numbers the requests this process sends, so an answer is matched
// to its request.
var lastSeq atomic.Uint32

// changer sends route-family change requests over a netlink socket and
// waits for each one's acknowledgement.
type changer struct{}

// NewChanger is the Changer of the running kernel.
func NewChanger() nettools.Changer { return changer{} }

func (changer) SetAddr(index int, p netip.Prefix) error {
	return exchange(func(seq uint32) []byte { return netinfo.AddrRequest(syscall.RTM_NEWADDR, index, p, seq) })
}

func (changer) DelAddr(index int, p netip.Prefix) error {
	return exchange(func(seq uint32) []byte { return netinfo.AddrRequest(syscall.RTM_DELADDR, index, p, seq) })
}

func (changer) AddRoute(r netinfo.Route) error {
	return exchange(func(seq uint32) []byte { return netinfo.RouteRequest(syscall.RTM_NEWROUTE, r, seq) })
}

func (changer) DelRoute(r netinfo.Route) error {
	return exchange(func(seq uint32) []byte { return netinfo.RouteRequest(syscall.RTM_DELROUTE, r, seq) })
}

// exchange sends the request build makes and returns what the kernel
// answered: nil, or the errno it refused with.
func exchange(build func(seq uint32) []byte) error {
	fd, err := syscall.Socket(syscall.AF_NETLINK, syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, syscall.NETLINK_ROUTE)
	if err != nil {
		return err
	}
	defer func() { _ = syscall.Close(fd) }()
	tv := syscall.NsecToTimeval(ackWait.Nanoseconds())
	if err := syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &tv); err != nil {
		return err
	}
	seq := lastSeq.Add(1)
	if err := syscall.Sendto(fd, build(seq), 0, &syscall.SockaddrNetlink{Family: syscall.AF_NETLINK}); err != nil {
		return err
	}
	return readAck(fd, seq)
}

// readAck reads the kernel's answer to seq.
func readAck(fd int, seq uint32) error {
	buf := make([]byte, ackBuffer)
	n, _, err := syscall.Recvfrom(fd, buf, 0)
	if err != nil {
		return err
	}
	msgs, err := syscall.ParseNetlinkMessage(buf[:n])
	if err != nil {
		return err
	}
	return netinfo.AckError(msgs, seq)
}
