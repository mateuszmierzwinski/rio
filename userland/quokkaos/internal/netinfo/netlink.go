package netinfo

import (
	"encoding/binary"
	"net"
	"net/netip"
	"syscall"
	"unsafe"
)

// ParseLinks reads an RTM_GETLINK dump. Messages of other types (the
// dump's end) are skipped.
func ParseLinks(msgs []syscall.NetlinkMessage) []Link {
	var links []Link
	for i := range msgs {
		m := &msgs[i]
		if m.Header.Type != syscall.RTM_NEWLINK || len(m.Data) < syscall.SizeofIfInfomsg {
			continue
		}
		info := (*syscall.IfInfomsg)(unsafe.Pointer(&m.Data[0])) // #nosec G103 -- the kernel's struct, length checked
		link := Link{Index: int(info.Index), Flags: info.Flags, Type: info.Type}
		attrs, err := syscall.ParseNetlinkRouteAttr(m)
		if err != nil {
			continue
		}
		applyLinkAttrs(&link, attrs)
		links = append(links, link)
	}
	return links
}

// applyLinkAttrs fills a link's name, MTU and hardware address.
func applyLinkAttrs(link *Link, attrs []syscall.NetlinkRouteAttr) {
	for _, a := range attrs {
		switch a.Attr.Type {
		case syscall.IFLA_IFNAME:
			link.Name = cString(a.Value)
		case syscall.IFLA_MTU:
			link.MTU = int(nativeUint32(a.Value))
		case syscall.IFLA_ADDRESS:
			link.MAC = net.HardwareAddr(append([]byte(nil), a.Value...))
		}
	}
}

// ParseAddrs reads an RTM_GETADDR dump.
func ParseAddrs(msgs []syscall.NetlinkMessage) []Addr {
	var addrs []Addr
	for i := range msgs {
		m := &msgs[i]
		if m.Header.Type != syscall.RTM_NEWADDR || len(m.Data) < syscall.SizeofIfAddrmsg {
			continue
		}
		info := (*syscall.IfAddrmsg)(unsafe.Pointer(&m.Data[0])) // #nosec G103 -- the kernel's struct, length checked
		attrs, err := syscall.ParseNetlinkRouteAttr(m)
		if err != nil {
			continue
		}
		if ip, ok := attrAddr(attrs, syscall.IFA_ADDRESS); ok {
			addrs = append(addrs, Addr{Index: int(info.Index), Prefix: netip.PrefixFrom(ip, int(info.Prefixlen)),
				Scope: info.Scope})
		}
	}
	return addrs
}

// ParseRoutes reads an RTM_GETROUTE dump.
func ParseRoutes(msgs []syscall.NetlinkMessage) []Route {
	var routes []Route
	for i := range msgs {
		m := &msgs[i]
		if m.Header.Type != syscall.RTM_NEWROUTE || len(m.Data) < syscall.SizeofRtMsg {
			continue
		}
		info := (*syscall.RtMsg)(unsafe.Pointer(&m.Data[0])) // #nosec G103 -- the kernel's struct, length checked
		attrs, err := syscall.ParseNetlinkRouteAttr(m)
		if err != nil || !isMainUnicast(info) {
			continue
		}
		routes = append(routes, routeOf(info, attrs))
	}
	return routes
}

// routeOf is one route: no RTA_DST is the default route (0.0.0.0/0), no
// RTA_GATEWAY is on-link.
func routeOf(info *syscall.RtMsg, attrs []syscall.NetlinkRouteAttr) Route {
	dst, ok := attrAddr(attrs, syscall.RTA_DST)
	if !ok {
		dst = netip.IPv4Unspecified()
	}
	gw, _ := attrAddr(attrs, syscall.RTA_GATEWAY)
	r := Route{Dst: netip.PrefixFrom(dst, int(info.Dst_len)), Gateway: gw}
	for _, a := range attrs {
		switch a.Attr.Type {
		case syscall.RTA_OIF:
			r.OutIndex = int(nativeUint32(a.Value))
		case syscall.RTA_PRIORITY:
			r.Metric = int(nativeUint32(a.Value))
		}
	}
	return r
}

// isMainUnicast is whether a route is one route(8) lists: the main table's
// unicast routes. Linux's dump also carries its local table (each own
// address, the broadcast addresses), which the routing table never shows.
func isMainUnicast(info *syscall.RtMsg) bool {
	return info.Table == syscall.RT_TABLE_MAIN && info.Type == syscall.RTN_UNICAST
}

// attrAddr is the address in the attribute of type typ, 4 or 16 bytes.
func attrAddr(attrs []syscall.NetlinkRouteAttr, typ uint16) (netip.Addr, bool) {
	for _, a := range attrs {
		if a.Attr.Type == typ {
			return netip.AddrFromSlice(a.Value)
		}
	}
	return netip.Addr{}, false
}

// cString is a NUL-terminated attribute value as a string.
func cString(b []byte) string {
	for i, c := range b {
		if c == 0 {
			return string(b[:i])
		}
	}
	return string(b)
}

// nativeUint32 is a 4-byte attribute in the machine's byte order, 0 when
// it is shorter.
func nativeUint32(b []byte) uint32 {
	if len(b) < 4 {
		return 0
	}
	return binary.NativeEndian.Uint32(b)
}
