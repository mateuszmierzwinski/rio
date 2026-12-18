package netos

import (
	"encoding/binary"
	"net"
	"net/netip"
	"strconv"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

// literalOfFamily is an address typed on the command line, refused when it
// is not of the family -4 or -6 asked for.
func literalOfFamily(a netip.Addr, family nettools.Family) (netip.Addr, error) {
	switch {
	case family == nettools.IPv4 && !a.Is4():
		return netip.Addr{}, errNotIPv4
	case family == nettools.IPv6 && !a.Is6():
		return netip.Addr{}, errNotIPv6
	}
	return a, nil
}

// lookupNetwork is the resolver's network for a family.
func lookupNetwork(family nettools.Family) string {
	switch family {
	case nettools.IPv4:
		return "ip4"
	case nettools.IPv6:
		return "ip6"
	}
	return "ip"
}

// sockaddrOf is a destination as the kernel takes it. A link-local IPv6
// address carries its zone as the scope id: a number, or an interface name.
func sockaddrOf(dst netip.Addr) syscall.Sockaddr {
	if dst.Is4() {
		return &syscall.SockaddrInet4{Addr: dst.As4()}
	}
	return &syscall.SockaddrInet6{Addr: dst.As16(), ZoneId: zoneIndex(dst.Zone())}
}

// zoneIndex is a zone's interface index: the number itself, or the index
// of the interface it names; 0 when it is neither.
func zoneIndex(zone string) uint32 {
	if zone == "" {
		return 0
	}
	if n, err := strconv.ParseUint(zone, 10, 32); err == nil {
		return uint32(n)
	}
	if ifc, err := net.InterfaceByName(zone); err == nil && ifc.Index > 0 {
		return uint32(ifc.Index) // #nosec G115 -- an interface index is positive and small
	}
	return 0
}

// addrOf is the sender of a reply, without a zone; false for an address
// that is no IP sender.
func addrOf(sa syscall.Sockaddr) (netip.Addr, bool) {
	switch a := sa.(type) {
	case *syscall.SockaddrInet4:
		return netip.AddrFrom4(a.Addr), true
	case *syscall.SockaddrInet6:
		return netip.AddrFrom16(a.Addr).Unmap(), true
	}
	return netip.Addr{}, false
}

// ttlOf is the TTL (IP_TTL) or hop limit (IPV6_HOPLIMIT) in a reply's
// control messages; -1 when they carry neither.
func ttlOf(oob []byte) int {
	msgs, err := syscall.ParseSocketControlMessage(oob)
	if err != nil {
		return -1
	}
	for _, m := range msgs {
		if isTTLMessage(m.Header) && len(m.Data) >= 4 {
			return int(int32(binary.NativeEndian.Uint32(m.Data))) // #nosec G115 -- a TTL, 0..255
		}
	}
	return -1
}

// isTTLMessage is whether a control message carries a TTL or hop limit.
func isTTLMessage(h syscall.Cmsghdr) bool {
	return (h.Level == syscall.IPPROTO_IP && h.Type == syscall.IP_TTL) ||
		(h.Level == syscall.IPPROTO_IPV6 && h.Type == syscall.IPV6_HOPLIMIT)
}
