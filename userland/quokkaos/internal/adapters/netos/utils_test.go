package netos

import (
	"encoding/binary"
	"errors"
	"net/netip"
	"syscall"
	"testing"
	"unsafe"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

// ttlMessage is one control message as the kernel lays it out: a header,
// then the int, padded to the alignment.
func ttlMessage(level, typ int32, ttl uint32) []byte {
	b := make([]byte, syscall.CmsgSpace(4))
	h := (*syscall.Cmsghdr)(unsafe.Pointer(&b[0])) // #nosec G103 -- building a test message in the kernel's layout
	h.Level, h.Type = level, typ
	h.SetLen(syscall.CmsgLen(4))
	binary.NativeEndian.PutUint32(b[syscall.CmsgLen(0):], ttl)
	return b
}

func TestTTLOf(t *testing.T) {
	if got := ttlOf(ttlMessage(syscall.IPPROTO_IP, syscall.IP_TTL, 57)); got != 57 {
		t.Errorf("IP_TTL: %d", got)
	}
	if got := ttlOf(ttlMessage(syscall.IPPROTO_IPV6, syscall.IPV6_HOPLIMIT, 255)); got != 255 {
		t.Errorf("IPV6_HOPLIMIT: %d", got)
	}
}

func TestTTLOfWithoutOne(t *testing.T) {
	for name, oob := range map[string][]byte{
		"none":      nil,
		"truncated": ttlMessage(syscall.IPPROTO_IP, syscall.IP_TTL, 57)[:10],
		"other":     ttlMessage(syscall.SOL_SOCKET, syscall.SCM_RIGHTS, 3),
	} {
		if got := ttlOf(oob); got != -1 {
			t.Errorf("%s: %d", name, got)
		}
	}
}

func TestLiteralOfFamily(t *testing.T) {
	v4, v6 := netip.MustParseAddr("10.0.0.1"), netip.MustParseAddr("fe80::1")
	if a, err := literalOfFamily(v4, nettools.AnyFamily); err != nil || a != v4 {
		t.Error("any family refused IPv4")
	}
	if _, err := literalOfFamily(v6, nettools.IPv4); !errors.Is(err, errNotIPv4) {
		t.Error("-4 took IPv6")
	}
	if _, err := literalOfFamily(v4, nettools.IPv6); !errors.Is(err, errNotIPv6) {
		t.Error("-6 took IPv4")
	}
}

func TestLookupNetwork(t *testing.T) {
	if lookupNetwork(nettools.IPv4) != "ip4" || lookupNetwork(nettools.IPv6) != "ip6" || lookupNetwork(nettools.AnyFamily) != "ip" {
		t.Fatal("wrong network")
	}
}

func TestSockaddrOf(t *testing.T) {
	if sa, ok := sockaddrOf(netip.MustParseAddr("10.0.0.1")).(*syscall.SockaddrInet4); !ok || sa.Addr != [4]byte{10, 0, 0, 1} {
		t.Errorf("IPv4: %v", sa)
	}
	sa, ok := sockaddrOf(netip.MustParseAddr("fe80::1%7")).(*syscall.SockaddrInet6)
	if !ok || sa.ZoneId != 7 || sa.Addr[0] != 0xfe || sa.Addr[15] != 1 {
		t.Errorf("IPv6: %v", sa)
	}
}

func TestZoneIndex(t *testing.T) {
	if zoneIndex("") != 0 || zoneIndex("3") != 3 || zoneIndex("no-such-interface") != 0 {
		t.Fatal("wrong index")
	}
	if zoneIndex("lo") == 0 {
		t.Skip("no interface named lo here")
	}
}

func TestAddrOf(t *testing.T) {
	if a, ok := addrOf(&syscall.SockaddrInet4{Addr: [4]byte{1, 2, 3, 4}}); !ok || a != netip.MustParseAddr("1.2.3.4") {
		t.Errorf("IPv4: %v", a)
	}
	six := &syscall.SockaddrInet6{Addr: netip.MustParseAddr("fe80::9").As16(), ZoneId: 2}
	if a, ok := addrOf(six); !ok || a != netip.MustParseAddr("fe80::9") {
		t.Errorf("IPv6: %v", a)
	}
	if _, ok := addrOf(&syscall.SockaddrUnix{Name: "x"}); ok {
		t.Error("a unix address was an IP sender")
	}
}

func TestIsTTLMessage(t *testing.T) {
	if !isTTLMessage(syscall.Cmsghdr{Level: syscall.IPPROTO_IP, Type: syscall.IP_TTL}) ||
		isTTLMessage(syscall.Cmsghdr{Level: syscall.IPPROTO_IP, Type: syscall.IPV6_HOPLIMIT}) {
		t.Fatal("wrong answer")
	}
}

func BenchmarkTTLOf(b *testing.B) {
	oob := ttlMessage(syscall.IPPROTO_IP, syscall.IP_TTL, 64)
	for b.Loop() {
		ttlOf(oob)
	}
}

func BenchmarkLiteralOfFamily(b *testing.B) {
	a := netip.MustParseAddr("10.0.0.1")
	for b.Loop() {
		_, _ = literalOfFamily(a, nettools.IPv4)
	}
}

func BenchmarkLookupNetwork(b *testing.B) {
	for b.Loop() {
		lookupNetwork(nettools.IPv6)
	}
}

func BenchmarkSockaddrOf(b *testing.B) {
	a := netip.MustParseAddr("fe80::1%2")
	for b.Loop() {
		sockaddrOf(a)
	}
}

func BenchmarkZoneIndex(b *testing.B) {
	for b.Loop() {
		zoneIndex("2")
	}
}

func BenchmarkAddrOf(b *testing.B) {
	sa := &syscall.SockaddrInet4{Addr: [4]byte{1, 2, 3, 4}}
	for b.Loop() {
		addrOf(sa)
	}
}

func BenchmarkIsTTLMessage(b *testing.B) {
	h := syscall.Cmsghdr{Level: syscall.IPPROTO_IPV6, Type: syscall.IPV6_HOPLIMIT}
	for b.Loop() {
		isTTLMessage(h)
	}
}
