package netinfo

import (
	"encoding/binary"
	"net/netip"
	"syscall"
	"testing"
	"unsafe"
)

// nlAttr is one route attribute, encoded and padded to four bytes.
func nlAttr(typ uint16, value []byte) []byte {
	b := make([]byte, 4, 4+len(value)+3)
	binary.NativeEndian.PutUint16(b, uint16(4+len(value)))
	binary.NativeEndian.PutUint16(b[2:], typ)
	b = append(b, value...)
	for len(b)%4 != 0 {
		b = append(b, 0)
	}
	return b
}

// nlMessage is one netlink message of type typ: header, body, attributes.
func nlMessage(typ uint16, body []byte, attrs ...[]byte) []byte {
	payload := append([]byte(nil), body...)
	for _, a := range attrs {
		payload = append(payload, a...)
	}
	b := make([]byte, syscall.NLMSG_HDRLEN, syscall.NLMSG_HDRLEN+len(payload))
	binary.NativeEndian.PutUint32(b, uint32(syscall.NLMSG_HDRLEN+len(payload)))
	binary.NativeEndian.PutUint16(b[4:], typ)
	return append(b, payload...)
}

// structBytes is a kernel struct's bytes.
func structBytes[T any](v *T) []byte {
	return unsafe.Slice((*byte)(unsafe.Pointer(v)), unsafe.Sizeof(*v))
}

func u32(v uint32) []byte { return binary.NativeEndian.AppendUint32(nil, v) }

// parse is the dump as the adapter receives it.
func parse(t *testing.T, raw ...[]byte) []syscall.NetlinkMessage {
	t.Helper()
	var all []byte
	for _, r := range raw {
		all = append(all, r...)
	}
	msgs, err := syscall.ParseNetlinkMessage(all)
	if err != nil {
		t.Fatal(err)
	}
	return msgs
}

func TestParseLinks(t *testing.T) {
	info := syscall.IfInfomsg{Index: 2, Flags: 0x1043, Type: 1}
	msgs := parse(t,
		nlMessage(syscall.RTM_NEWLINK, structBytes(&info), nlAttr(syscall.IFLA_IFNAME, []byte("eth0\x00")),
			nlAttr(syscall.IFLA_MTU, u32(1500)), nlAttr(syscall.IFLA_ADDRESS, []byte{0x6c, 0xcf, 0x39, 0, 0x5b, 0x2e})),
		nlMessage(syscall.NLMSG_DONE, u32(0)))
	links := ParseLinks(msgs)
	if len(links) != 1 {
		t.Fatalf("%+v", links)
	}
	l := links[0]
	if l.Index != 2 || l.Name != "eth0" || l.MTU != 1500 || l.MAC.String() != "6c:cf:39:00:5b:2e" || l.Flags != 0x1043 || l.Type != 1 {
		t.Fatalf("%+v", l)
	}
}

func TestParseAddrs(t *testing.T) {
	v4 := syscall.IfAddrmsg{Family: syscall.AF_INET, Prefixlen: 24, Index: 2}
	v6 := syscall.IfAddrmsg{Family: syscall.AF_INET6, Prefixlen: 64, Scope: 253, Index: 2}
	ll := netip.MustParseAddr("fe80::6ecf:39ff:fe00:5b2e").As16()
	msgs := parse(t,
		nlMessage(syscall.RTM_NEWADDR, structBytes(&v4), nlAttr(syscall.IFA_ADDRESS, []byte{192, 168, 86, 20})),
		nlMessage(syscall.RTM_NEWADDR, structBytes(&v6), nlAttr(syscall.IFA_ADDRESS, ll[:])),
		nlMessage(syscall.RTM_NEWADDR, structBytes(&v4)), // no address: skipped
	)
	addrs := ParseAddrs(msgs)
	if len(addrs) != 2 || addrs[0].Prefix != netip.MustParsePrefix("192.168.86.20/24") || addrs[1].Scope != 253 ||
		addrs[1].Prefix.Addr().String() != "fe80::6ecf:39ff:fe00:5b2e" {
		t.Fatalf("%+v", addrs)
	}
}

func TestParseRoutes(t *testing.T) {
	subnet := syscall.RtMsg{Family: syscall.AF_INET, Dst_len: 24, Table: syscall.RT_TABLE_MAIN, Type: syscall.RTN_UNICAST}
	def := syscall.RtMsg{Family: syscall.AF_INET, Table: syscall.RT_TABLE_MAIN, Type: syscall.RTN_UNICAST}
	local := syscall.RtMsg{Family: syscall.AF_INET, Dst_len: 32, Table: syscall.RT_TABLE_LOCAL, Type: syscall.RTN_LOCAL}
	msgs := parse(t,
		nlMessage(syscall.RTM_NEWROUTE, structBytes(&subnet), nlAttr(syscall.RTA_DST, []byte{192, 168, 86, 0}), nlAttr(syscall.RTA_OIF, u32(2))),
		nlMessage(syscall.RTM_NEWROUTE, structBytes(&def), nlAttr(syscall.RTA_GATEWAY, []byte{192, 168, 86, 1}), nlAttr(syscall.RTA_OIF, u32(2)),
			nlAttr(syscall.RTA_PRIORITY, u32(600))),
		nlMessage(syscall.RTM_NEWROUTE, structBytes(&local), nlAttr(syscall.RTA_DST, []byte{127, 0, 0, 1})),
	)
	routes := ParseRoutes(msgs)
	if len(routes) != 2 {
		t.Fatalf("%+v", routes)
	}
	if routes[0].Dst != netip.MustParsePrefix("192.168.86.0/24") || routes[0].Gateway.IsValid() || routes[0].OutIndex != 2 {
		t.Fatalf("subnet %+v", routes[0])
	}
	if routes[1].Dst != netip.MustParsePrefix("0.0.0.0/0") || routes[1].Gateway != netip.MustParseAddr("192.168.86.1") || routes[1].Metric != 600 {
		t.Fatalf("default %+v", routes[1])
	}
}

// A message too short for its struct is skipped, never read past.
func TestParseSkipsShortMessages(t *testing.T) {
	msgs := parse(t, nlMessage(syscall.RTM_NEWLINK, []byte{1, 2, 3, 4}), nlMessage(syscall.RTM_NEWADDR, []byte{1, 2, 3, 4}),
		nlMessage(syscall.RTM_NEWROUTE, []byte{1, 2, 3, 4}))
	if len(ParseLinks(msgs)) != 0 || len(ParseAddrs(msgs)) != 0 || len(ParseRoutes(msgs)) != 0 {
		t.Fatal("a short message was parsed")
	}
}

func TestCStringAndNativeUint32(t *testing.T) {
	if cString([]byte("lo\x00junk")) != "lo" || cString([]byte("eth0")) != "eth0" {
		t.Error("cString")
	}
	if nativeUint32(u32(7)) != 7 || nativeUint32([]byte{1}) != 0 {
		t.Error("nativeUint32")
	}
}

func BenchmarkCString(b *testing.B) {
	v := []byte("eth0\x00")
	for b.Loop() {
		cString(v)
	}
}

func BenchmarkNativeUint32(b *testing.B) {
	v := u32(1500)
	for b.Loop() {
		nativeUint32(v)
	}
}
