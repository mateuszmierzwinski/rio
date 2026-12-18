package nettools

import (
	"errors"
	"net/netip"
	"reflect"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

func TestFlagListAndLetters(t *testing.T) {
	if flagList(0x1043) != "UP,BROADCAST,RUNNING,MULTICAST" || flagList(0) != "" {
		t.Error("flagList")
	}
	if flagLetters(0x1043) != "BMRU" || flagLetters(0x49) != "LRU" {
		t.Errorf("flagLetters %q %q", flagLetters(0x1043), flagLetters(0x49))
	}
}

func TestNetmaskAndBroadcast(t *testing.T) {
	for bits, want := range map[int]string{0: "0.0.0.0", 8: "255.0.0.0", 24: "255.255.255.0", 32: "255.255.255.255", 33: "255.255.255.255"} {
		if got := netmask(bits).String(); got != want {
			t.Errorf("/%d: %s", bits, got)
		}
	}
	if broadcast(netip.MustParsePrefix("192.168.86.20/24")).String() != "192.168.86.255" ||
		broadcast(netip.MustParsePrefix("10.0.0.1/8")).String() != "10.255.255.255" {
		t.Error("broadcast")
	}
}

func TestHumanBytes(t *testing.T) {
	for n, want := range map[uint64]string{0: "0.0 B", 120: "120.0 B", 9292: "9.1 KiB", 3 << 20: "3.0 MiB", 5 << 40: "5.0 TiB", 5 << 50: "5120.0 TiB"} {
		if got := humanBytes(n); got != want {
			t.Errorf("%d: %s", n, got)
		}
	}
}

func TestEndpoint(t *testing.T) {
	for in, want := range map[string]string{"0.0.0.0:0": "0.0.0.0:*", "[::]:22": ":::22", "10.0.0.1:53": "10.0.0.1:53"} {
		if got := endpoint(netip.MustParseAddrPort(in)); got != want {
			t.Errorf("%s: %s", in, got)
		}
	}
}

func TestEchoMessages(t *testing.T) {
	m := echoRequest(258, 4, echo4)
	if !reflect.DeepEqual(m, []byte{8, 0, 0, 0, 0, 0, 1, 2, 0x10, 0x11, 0x12, 0x13}) {
		t.Fatalf("%v", m)
	}
	if _, ok := echoReplySeq(m, echo4); ok {
		t.Error("a request read as a reply")
	}
	reply := append([]byte(nil), m...)
	reply[0] = icmpEchoReply
	if seq, ok := echoReplySeq(reply, echo4); !ok || seq != 258 || !sameData(m, reply) {
		t.Error("reply")
	}
	if _, ok := echoReplySeq([]byte{0, 0}, echo4); ok {
		t.Error("a short message read as a reply")
	}
	reply[9] ^= 1
	if sameData(m, reply) || sameData(m, reply[:9]) {
		t.Error("changed data matched")
	}
}

func TestLossAndSummary(t *testing.T) {
	if lossPercent(0, 0) != 0 || lossPercent(4, 3) != 25 || lossPercent(3, 0) != 100 || lossPercent(3, 2) != 33 {
		t.Error("lossPercent")
	}
	s := summarize([]time.Duration{time.Millisecond, 3 * time.Millisecond})
	if s.min != time.Millisecond || s.max != 3*time.Millisecond || s.avg != 2*time.Millisecond || s.mdev != time.Millisecond {
		t.Errorf("%+v", s)
	}
	if summarize(nil) != (rttSummary{}) {
		t.Error("empty")
	}
	if millis(1500*time.Microsecond) != "1.500" {
		t.Error("millis")
	}
}

func BenchmarkFlagList(b *testing.B) {
	for b.Loop() {
		flagList(0x1043)
	}
}

func BenchmarkFlagLetters(b *testing.B) {
	for b.Loop() {
		flagLetters(0x1043)
	}
}

func BenchmarkNetmask(b *testing.B) {
	for b.Loop() {
		netmask(24)
	}
}

func BenchmarkBroadcast(b *testing.B) {
	p := netip.MustParsePrefix("192.168.86.20/24")
	for b.Loop() {
		broadcast(p)
	}
}

func BenchmarkHumanBytes(b *testing.B) {
	for b.Loop() {
		humanBytes(9292)
	}
}

func BenchmarkEndpoint(b *testing.B) {
	ap := netip.MustParseAddrPort("[::]:22")
	for b.Loop() {
		endpoint(ap)
	}
}

func BenchmarkEchoRequest(b *testing.B) {
	for b.Loop() {
		echoRequest(1, 56, echo4)
	}
}

func BenchmarkEchoReplySeq(b *testing.B) {
	m := echoRequest(1, 56, echo4)
	m[0] = icmpEchoReply
	for b.Loop() {
		echoReplySeq(m, echo4)
	}
}

func BenchmarkSameData(b *testing.B) {
	m := echoRequest(1, 56, echo4)
	for b.Loop() {
		sameData(m, m)
	}
}

func BenchmarkLossPercent(b *testing.B) {
	for b.Loop() {
		lossPercent(10, 7)
	}
}

func BenchmarkSummarize(b *testing.B) {
	r := []time.Duration{time.Millisecond, 2 * time.Millisecond, 3 * time.Millisecond}
	for b.Loop() {
		summarize(r)
	}
}

func BenchmarkMillis(b *testing.B) {
	for b.Loop() {
		millis(1500 * time.Microsecond)
	}
}

func TestEchoMessagesOverIPv6(t *testing.T) {
	m := echoRequest(7, 0, echo6)
	if m[0] != icmp6EchoRequest {
		t.Fatalf("%v", m)
	}
	m[0] = icmp6EchoReply
	if seq, ok := echoReplySeq(m, echo6); !ok || seq != 7 {
		t.Error("an ICMPv6 reply not read")
	}
	if _, ok := echoReplySeq(m, echo4); ok {
		t.Error("an ICMPv6 reply read as an ICMP one")
	}
}

func TestEchoKindAndFamilyOf(t *testing.T) {
	v4, v6 := netip.MustParseAddr("10.0.0.1"), netip.MustParseAddr("fe80::1%eth0")
	if echoKindOf(v4) != echo4 || echoKindOf(v6) != echo6 || familyOf(v4) != IPv4 || familyOf(v6) != IPv6 {
		t.Fatal("wrong kind or family")
	}
}

func TestSameHostIgnoresTheZone(t *testing.T) {
	if !sameHost(netip.MustParseAddr("fe80::1%eth0"), netip.MustParseAddr("fe80::1")) {
		t.Error("a zone made two hosts")
	}
	if sameHost(netip.MustParseAddr("fe80::1"), netip.MustParseAddr("fe80::2")) {
		t.Error("two hosts made one")
	}
}

func TestIsExpected(t *testing.T) {
	from := netip.MustParseAddr("10.0.0.1")
	want := expectedReply{seq: 3, from: from, kind: echo4}
	m := echoRequest(3, 0, echo4)
	m[0] = icmpEchoReply
	if !isExpected(want, EchoReply{From: from, Msg: m}) {
		t.Error("the reply was not expected")
	}
	if isExpected(want, EchoReply{From: netip.MustParseAddr("10.0.0.2"), Msg: m}) {
		t.Error("another host's reply was expected")
	}
	want.seq = 4
	if isExpected(want, EchoReply{From: from, Msg: m}) {
		t.Error("another sequence number was expected")
	}
}

func TestChosenFamily(t *testing.T) {
	if chosenFamily(false, false) != AnyFamily || chosenFamily(true, false) != IPv4 ||
		chosenFamily(false, true) != IPv6 || chosenFamily(true, true) != bothFamilies {
		t.Fatal("wrong family")
	}
}

func BenchmarkEchoKindOf(b *testing.B) {
	a := netip.MustParseAddr("fe80::1")
	for b.Loop() {
		echoKindOf(a)
	}
}

func BenchmarkFamilyOf(b *testing.B) {
	a := netip.MustParseAddr("10.0.0.1")
	for b.Loop() {
		familyOf(a)
	}
}

func BenchmarkSameHost(b *testing.B) {
	a, c := netip.MustParseAddr("fe80::1%eth0"), netip.MustParseAddr("fe80::1")
	for b.Loop() {
		sameHost(a, c)
	}
}

func BenchmarkIsExpected(b *testing.B) {
	from := netip.MustParseAddr("10.0.0.1")
	m := echoRequest(3, 56, echo4)
	m[0] = icmpEchoReply
	want, reply := expectedReply{seq: 3, from: from, kind: echo4}, EchoReply{From: from, Msg: m}
	for b.Loop() {
		isExpected(want, reply)
	}
}

func BenchmarkChosenFamily(b *testing.B) {
	for b.Loop() {
		chosenFamily(false, true)
	}
}

func TestProgramColumn(t *testing.T) {
	owners := map[uint64]netinfo.Process{7: {PID: 42, Name: "sshd"}}
	if got := programColumn(owners, 7); got != "42/sshd" {
		t.Errorf("owned: %q", got)
	}
	for _, ino := range []uint64{0, 8} {
		if got := programColumn(owners, ino); got != "-" {
			t.Errorf("inode %d: %q", ino, got)
		}
	}
	if got := programColumn(nil, 7); got != "-" {
		t.Errorf("no owners: %q", got)
	}
}

func BenchmarkProgramColumn(b *testing.B) {
	owners := map[uint64]netinfo.Process{7: {PID: 42, Name: "sshd"}}
	for b.Loop() {
		programColumn(owners, 7)
	}
}

func TestParseIfconfigChange(t *testing.T) {
	if c, err := parseIfconfigChange([]string{"up"}); err != nil || !c.up {
		t.Error("up")
	}
	if _, err := parseIfconfigChange([]string{"down"}); !errors.Is(err, errCannotDown) {
		t.Error("down")
	}
	if c, err := parseIfconfigChange([]string{"0.0.0.0"}); err != nil || !c.clear {
		t.Error("0.0.0.0 did not clear")
	}
	if c, err := parseIfconfigChange([]string{"10.0.0.1", "netmask", "255.255.255.0"}); err != nil || c.addr.Bits() != 24 || c.clear {
		t.Errorf("netmask: %+v %v", c, err)
	}
	if _, err := parseIfconfigChange([]string{"10.0.0.1", "mtu", "1500"}); !errors.Is(err, errNotSupported) {
		t.Error("mtu accepted")
	}
}

func TestParsePrefix(t *testing.T) {
	cases := map[[2]string]string{
		{"10.0.0.1", ""}: "10.0.0.1/8", {"172.16.0.1", ""}: "172.16.0.1/16", {"192.168.1.1", ""}: "192.168.1.1/24",
		{"10.0.0.1/12", ""}: "10.0.0.1/12", {"10.0.0.1", "255.255.255.252"}: "10.0.0.1/30",
	}
	for in, want := range cases {
		if p, err := parsePrefix(in[0], in[1]); err != nil || p.String() != want {
			t.Errorf("%v: %v %v", in, p, err)
		}
	}
	for _, bad := range [][2]string{{"10.0.0", ""}, {"fe80::1", ""}, {"10.0.0.1/40", ""}, {"10.0.0.1/8", "255.0.0.0"}, {"::1/64", ""}} {
		if _, err := parsePrefix(bad[0], bad[1]); !errors.Is(err, errBadAddress) {
			t.Errorf("%v accepted: %v", bad, err)
		}
	}
}

func TestMaskBits(t *testing.T) {
	a := netip.MustParseAddr("10.0.0.1")
	if n, err := maskBits("255.255.240.0", a); err != nil || n != 20 {
		t.Errorf("%d %v", n, err)
	}
	if n, err := maskBits("0.0.0.0", a); err != nil || n != 0 {
		t.Errorf("zero mask: %d %v", n, err)
	}
	for _, bad := range []string{"255.0.255.0", "x", "ffff::"} {
		if _, err := maskBits(bad, a); !errors.Is(err, errBadNetmask) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestClassBits(t *testing.T) {
	for addr, want := range map[string]int{"1.2.3.4": 8, "127.0.0.1": 8, "128.0.0.1": 16, "191.1.1.1": 16, "192.0.0.1": 24, "223.1.1.1": 24} {
		if got := classBits(netip.MustParseAddr(addr)); got != want {
			t.Errorf("%s: %d", addr, got)
		}
	}
}

func TestParseRouteChange(t *testing.T) {
	c, err := parseRouteChange([]string{"add", "-net", "10.9.0.0", "netmask", "255.255.0.0", "gw", "192.168.86.9", "dev", "eth0"})
	if err != nil || !c.add || c.route.Dst.String() != "10.9.0.0/16" || c.route.Gateway.String() != "192.168.86.9" || c.dev != "eth0" {
		t.Fatalf("%+v %v", c, err)
	}
	for _, bad := range [][]string{{}, {"add"}, {"move", "default"}, {"add", "-net"}, {"add", "default", "gw"}, {"del", "default", "netmask", "255.0.0.0"}} {
		if _, err := parseRouteChange(bad); err == nil {
			t.Errorf("%v accepted", bad)
		}
	}
}

func TestRouteOptions(t *testing.T) {
	if o, err := routeOptions([]string{"gateway", "1.2.3.4", "dev", "eth0"}); err != nil || o["gw"] != "1.2.3.4" || o["dev"] != "eth0" {
		t.Errorf("%v %v", o, err)
	}
	if _, err := routeOptions([]string{"gw"}); !errors.Is(err, errBadRoute) {
		t.Error("an option without a value")
	}
	if _, err := routeOptions([]string{"metric", "1"}); !errors.Is(err, errNotSupported) {
		t.Error("metric accepted")
	}
}

func TestRouteTarget(t *testing.T) {
	for in, want := range map[[3]string]string{
		{"", "default", ""}: "0.0.0.0/0", {"-net", "10.9.1.2", "255.255.0.0"}: "10.9.0.0/16",
		{"-host", "10.1.2.3", ""}: "10.1.2.3/32", {"", "10.1.2.3", "255.255.255.255"}: "10.1.2.3/32",
	} {
		if p, err := routeTarget(in[0], in[1], in[2]); err != nil || p.String() != want {
			t.Errorf("%v: %v %v", in, p, err)
		}
	}
	if _, err := routeTarget("-host", "10.1.2.3", "255.0.0.0"); !errors.Is(err, errBadRoute) {
		t.Error("a host with a short mask")
	}
}

func TestOptionalAddr(t *testing.T) {
	if a, err := optionalAddr(""); err != nil || a.IsValid() {
		t.Error("empty")
	}
	if a, err := optionalAddr("10.0.0.1"); err != nil || a.String() != "10.0.0.1" {
		t.Error("address")
	}
	if _, err := optionalAddr("fe80::1"); !errors.Is(err, errBadAddress) {
		t.Error("IPv6 accepted")
	}
}

func TestIndexOfAndIPv4Of(t *testing.T) {
	links := []netinfo.Link{{Index: 1, Name: "lo"}, {Index: 2, Name: "eth0"}}
	if i, err := indexOf(links, "eth0"); err != nil || i != 2 {
		t.Error("eth0")
	}
	if _, err := indexOf(links, "wlan0"); !errors.Is(err, errNoSuchInterface) {
		t.Error("wlan0")
	}
	addrs := []netinfo.Addr{{Index: 2, Prefix: netip.MustParsePrefix("fe80::1/64")}, {Index: 2, Prefix: netip.MustParsePrefix("10.0.0.5/8")}}
	if p, ok := ipv4Of(addrs, 2); !ok || p.String() != "10.0.0.5/8" {
		t.Error("IPv4 of eth0")
	}
	if _, ok := ipv4Of(addrs, 1); ok {
		t.Error("an address for lo")
	}
}

func TestSplitAtCommand(t *testing.T) {
	opts, cmd := splitAtCommand([]string{"-n", "add", "-net", "x"}, "add", "del")
	if len(opts) != 1 || len(cmd) != 3 || cmd[1] != "-net" {
		t.Errorf("%v %v", opts, cmd)
	}
	if opts, cmd := splitAtCommand([]string{"-n"}, "add"); len(opts) != 1 || cmd != nil {
		t.Errorf("no command: %v %v", opts, cmd)
	}
}

func BenchmarkParseIfconfigChange(b *testing.B) {
	for b.Loop() {
		_, _ = parseIfconfigChange([]string{"10.0.0.1", "netmask", "255.255.255.0"})
	}
}

func BenchmarkParsePrefix(b *testing.B) {
	for b.Loop() {
		_, _ = parsePrefix("10.0.0.1", "255.255.255.0")
	}
}

func BenchmarkMaskBits(b *testing.B) {
	a := netip.MustParseAddr("10.0.0.1")
	for b.Loop() {
		_, _ = maskBits("255.255.240.0", a)
	}
}

func BenchmarkClassBits(b *testing.B) {
	a := netip.MustParseAddr("172.16.0.1")
	for b.Loop() {
		classBits(a)
	}
}

func BenchmarkParseRouteChange(b *testing.B) {
	words := []string{"add", "-net", "10.9.0.0", "netmask", "255.255.0.0", "gw", "192.168.86.9"}
	for b.Loop() {
		_, _ = parseRouteChange(words)
	}
}

func BenchmarkRouteOptions(b *testing.B) {
	words := []string{"gw", "1.2.3.4", "dev", "eth0"}
	for b.Loop() {
		_, _ = routeOptions(words)
	}
}

func BenchmarkRouteTarget(b *testing.B) {
	for b.Loop() {
		_, _ = routeTarget("-net", "10.9.0.0", "255.255.0.0")
	}
}

func BenchmarkOptionalAddr(b *testing.B) {
	for b.Loop() {
		_, _ = optionalAddr("10.0.0.1")
	}
}

func BenchmarkIndexOf(b *testing.B) {
	links := []netinfo.Link{{Index: 1, Name: "lo"}, {Index: 2, Name: "eth0"}}
	for b.Loop() {
		_, _ = indexOf(links, "eth0")
	}
}

func BenchmarkIPv4Of(b *testing.B) {
	addrs := []netinfo.Addr{{Index: 2, Prefix: netip.MustParsePrefix("10.0.0.5/8")}}
	for b.Loop() {
		ipv4Of(addrs, 2)
	}
}

func BenchmarkSplitAtCommand(b *testing.B) {
	args := []string{"-n", "add", "default"}
	for b.Loop() {
		splitAtCommand(args, "add", "del")
	}
}

func TestBadValue(t *testing.T) {
	err := badValue(errBadNetmask, "x\ny")
	if !errors.Is(err, errBadNetmask) || err.Error() != `bad netmask: "x\ny"` {
		t.Fatalf("%v", err)
	}
}

func BenchmarkBadValue(b *testing.B) {
	for b.Loop() {
		_ = badValue(errBadAddress, "10.0.0")
	}
}
