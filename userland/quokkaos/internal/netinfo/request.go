package netinfo

import (
	"encoding/binary"
	"net/netip"
	"syscall"
)

// The sizes of what a change request is made of.
const (
	sizeofAttrHdr = 4
	rtprotBoot    = 3   // RTPROT_BOOT: set by hand, as route(8) marks it
	rtScopeLink   = 253 // RT_SCOPE_LINK: a route needing no gateway
)

// AddrRequest is an RTM_NEWADDR or RTM_DELADDR for one IPv4 address on the
// interface index, asking for an acknowledgement. A new address replaces the
// one the interface has, as ifconfig's does.
func AddrRequest(typ uint16, index int, p netip.Prefix, seq uint32) []byte {
	flags := uint16(syscall.NLM_F_REQUEST | syscall.NLM_F_ACK)
	if typ == syscall.RTM_NEWADDR {
		flags |= syscall.NLM_F_CREATE | syscall.NLM_F_REPLACE
	}
	b := header(typ, flags, seq)
	b = append(b, syscall.AF_INET, byte(p.Bits()), 0, 0)   // #nosec G115 -- 0..32
	b = binary.NativeEndian.AppendUint32(b, uint32(index)) // #nosec G115 -- an interface index
	a := p.Addr().As4()
	b = appendAttr(b, syscall.IFA_LOCAL, a[:])
	b = appendAttr(b, syscall.IFA_ADDRESS, a[:])
	return finish(b)
}

// RouteRequest is an RTM_NEWROUTE or RTM_DELROUTE for r in the main table,
// asking for an acknowledgement. A new route must not exist yet (NLM_F_EXCL),
// as route(8) refuses to add one twice.
func RouteRequest(typ uint16, r Route, seq uint32) []byte {
	flags := uint16(syscall.NLM_F_REQUEST | syscall.NLM_F_ACK)
	if typ == syscall.RTM_NEWROUTE {
		flags |= syscall.NLM_F_CREATE | syscall.NLM_F_EXCL
	}
	b := header(typ, flags, seq)
	b = append(b, syscall.AF_INET, byte(r.Dst.Bits()), 0, 0, syscall.RT_TABLE_MAIN, // #nosec G115 -- 0..32
		rtprotBoot, routeScope(r), syscall.RTN_UNICAST)
	b = binary.NativeEndian.AppendUint32(b, 0)
	return finish(appendRouteAttrs(b, r))
}

// appendRouteAttrs adds the destination (none for the default route), the
// gateway and the output interface, each only when the route has one.
func appendRouteAttrs(b []byte, r Route) []byte {
	if r.Dst.Bits() > 0 {
		dst := r.Dst.Masked().Addr().As4()
		b = appendAttr(b, syscall.RTA_DST, dst[:])
	}
	if r.Gateway.IsValid() {
		gw := r.Gateway.As4()
		b = appendAttr(b, syscall.RTA_GATEWAY, gw[:])
	}
	if r.OutIndex > 0 {
		b = appendAttr(b, syscall.RTA_OIF, binary.NativeEndian.AppendUint32(nil, uint32(r.OutIndex))) // #nosec G115 -- an interface index
	}
	return b
}

// routeScope is universe for a route through a gateway, link for one
// reached directly.
func routeScope(r Route) byte {
	if r.Gateway.IsValid() {
		return syscall.RT_SCOPE_UNIVERSE
	}
	return rtScopeLink
}

// header starts a message: its length is filled by finish.
func header(typ, flags uint16, seq uint32) []byte {
	b := make([]byte, 4, 64)
	b = binary.NativeEndian.AppendUint16(b, typ)
	b = binary.NativeEndian.AppendUint16(b, flags)
	b = binary.NativeEndian.AppendUint32(b, seq)
	return binary.NativeEndian.AppendUint32(b, 0) // the kernel fills in our port
}

// appendAttr adds one attribute, padded to four bytes.
func appendAttr(b []byte, typ uint16, value []byte) []byte {
	b = binary.NativeEndian.AppendUint16(b, uint16(sizeofAttrHdr+len(value))) // #nosec G115 -- a few bytes
	b = binary.NativeEndian.AppendUint16(b, typ)
	b = append(b, value...)
	for len(b)%4 != 0 {
		b = append(b, 0)
	}
	return b
}

// finish writes the message's length into its header.
func finish(b []byte) []byte {
	binary.NativeEndian.PutUint32(b, uint32(len(b))) // #nosec G115 -- under a hundred bytes
	return b
}

// AckError is what the kernel answered to request seq: nil for an
// acknowledgement, the errno it refused with otherwise, and errNoAck when
// msgs hold no answer to seq.
func AckError(msgs []syscall.NetlinkMessage, seq uint32) error {
	for _, m := range msgs {
		if m.Header.Type != syscall.NLMSG_ERROR || m.Header.Seq != seq || len(m.Data) < 4 {
			continue
		}
		if code := int32(binary.NativeEndian.Uint32(m.Data)); code != 0 { // #nosec G115 -- the kernel's negative errno
			return syscall.Errno(-code)
		}
		return nil
	}
	return errNoAck
}
