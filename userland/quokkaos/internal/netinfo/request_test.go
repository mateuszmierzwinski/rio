package netinfo

import (
	"encoding/binary"
	"errors"
	"net/netip"
	"syscall"
	"testing"
	"unsafe"
)

// parseOne reads back a request the way the kernel would.
func parseOne(t *testing.T, b []byte) (syscall.NetlinkMessage, []syscall.NetlinkRouteAttr) {
	t.Helper()
	msgs, err := syscall.ParseNetlinkMessage(b)
	if err != nil || len(msgs) != 1 || int(msgs[0].Header.Len) != len(b) {
		t.Fatalf("%v %v", msgs, err)
	}
	attrs, err := syscall.ParseNetlinkRouteAttr(&msgs[0])
	if err != nil {
		t.Fatal(err)
	}
	return msgs[0], attrs
}

func TestAddrRequest(t *testing.T) {
	m, attrs := parseOne(t, AddrRequest(syscall.RTM_NEWADDR, 2, netip.MustParsePrefix("10.1.2.3/16"), 7))
	info := (*syscall.IfAddrmsg)(unsafe.Pointer(&m.Data[0])) // #nosec G103 -- reading back the struct written
	if m.Header.Type != syscall.RTM_NEWADDR || m.Header.Seq != 7 || m.Header.Flags&syscall.NLM_F_ACK == 0 ||
		m.Header.Flags&syscall.NLM_F_REPLACE == 0 || info.Family != syscall.AF_INET || info.Prefixlen != 16 || info.Index != 2 {
		t.Fatalf("%+v %+v", m.Header, info)
	}
	if a, ok := attrAddr(attrs, syscall.IFA_LOCAL); !ok || a != netip.MustParseAddr("10.1.2.3") {
		t.Fatalf("IFA_LOCAL %v", a)
	}
	m, _ = parseOne(t, AddrRequest(syscall.RTM_DELADDR, 2, netip.MustParsePrefix("10.1.2.3/16"), 8))
	if m.Header.Flags&syscall.NLM_F_CREATE != 0 {
		t.Fatal("a delete asked to create")
	}
}

func TestRouteRequest(t *testing.T) {
	r := Route{Dst: netip.MustParsePrefix("10.9.0.0/16"), Gateway: netip.MustParseAddr("192.168.86.9"), OutIndex: 2}
	m, attrs := parseOne(t, RouteRequest(syscall.RTM_NEWROUTE, r, 3))
	info := (*syscall.RtMsg)(unsafe.Pointer(&m.Data[0])) // #nosec G103 -- reading back the struct written
	if m.Header.Flags&syscall.NLM_F_EXCL == 0 || info.Dst_len != 16 || info.Table != syscall.RT_TABLE_MAIN ||
		info.Type != syscall.RTN_UNICAST || info.Scope != syscall.RT_SCOPE_UNIVERSE {
		t.Fatalf("%+v %+v", m.Header, info)
	}
	got := routeOf(info, attrs)
	if got.Dst != r.Dst || got.Gateway != r.Gateway || got.OutIndex != 2 {
		t.Fatalf("%+v", got)
	}
}

func TestRouteRequestForTheDefaultRouteHasNoDestination(t *testing.T) {
	r := Route{Dst: netip.MustParsePrefix("0.0.0.0/0"), Gateway: netip.MustParseAddr("192.168.86.1")}
	_, attrs := parseOne(t, RouteRequest(syscall.RTM_DELROUTE, r, 4))
	if _, ok := attrAddr(attrs, syscall.RTA_DST); ok {
		t.Fatal("RTA_DST on the default route")
	}
	if _, ok := attrAddr(attrs, syscall.RTA_GATEWAY); !ok {
		t.Fatal("no gateway")
	}
	onLink := Route{Dst: netip.MustParsePrefix("10.0.0.0/8")}
	if routeScope(onLink) != rtScopeLink || routeScope(r) != syscall.RT_SCOPE_UNIVERSE {
		t.Fatal("wrong scope")
	}
}

// ack is the kernel's NLMSG_ERROR answer to seq carrying code.
func ack(seq uint32, code int32) []syscall.NetlinkMessage {
	data := binary.NativeEndian.AppendUint32(nil, uint32(code)) // #nosec G115 -- a test errno
	return []syscall.NetlinkMessage{{Header: syscall.NlMsghdr{Type: syscall.NLMSG_ERROR, Seq: seq}, Data: data}}
}

func TestAckError(t *testing.T) {
	if err := AckError(ack(5, 0), 5); err != nil {
		t.Errorf("acknowledgement: %v", err)
	}
	if err := AckError(ack(5, -1), 5); !errors.Is(err, syscall.EPERM) {
		t.Errorf("EPERM: %v", err)
	}
	if err := AckError(ack(4, 0), 5); !errors.Is(err, errNoAck) {
		t.Errorf("another request's answer: %v", err)
	}
	short := []syscall.NetlinkMessage{{Header: syscall.NlMsghdr{Type: syscall.NLMSG_ERROR, Seq: 5}}}
	if err := AckError(short, 5); !errors.Is(err, errNoAck) {
		t.Errorf("a short answer: %v", err)
	}
}

func TestAppendAttrPads(t *testing.T) {
	b := appendAttr(nil, 1, []byte{1, 2, 3})
	if len(b) != 8 || binary.NativeEndian.Uint16(b) != 7 {
		t.Fatalf("%v", b)
	}
}

func BenchmarkAddrRequest(b *testing.B) {
	p := netip.MustParsePrefix("10.1.2.3/16")
	for b.Loop() {
		AddrRequest(syscall.RTM_NEWADDR, 2, p, 1)
	}
}

func BenchmarkRouteRequest(b *testing.B) {
	r := Route{Dst: netip.MustParsePrefix("10.9.0.0/16"), Gateway: netip.MustParseAddr("192.168.86.9"), OutIndex: 2}
	for b.Loop() {
		RouteRequest(syscall.RTM_NEWROUTE, r, 1)
	}
}

func BenchmarkAckError(b *testing.B) {
	msgs := ack(5, 0)
	for b.Loop() {
		_ = AckError(msgs, 5)
	}
}
