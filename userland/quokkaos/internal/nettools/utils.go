package nettools

import (
	"encoding/binary"
	"fmt"
	"math"
	"math/bits"
	"net/netip"
	"slices"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// Linux's interface flags (IFF_*), in the order ifconfig names them.
var flagNames = []struct {
	bit  uint32
	name string
}{
	{0x1, "UP"}, {0x2, "BROADCAST"}, {0x4, "DEBUG"}, {0x8, "LOOPBACK"}, {0x10, "POINTOPOINT"},
	{0x20, "NOTRAILERS"}, {0x40, "RUNNING"}, {0x80, "NOARP"}, {0x100, "PROMISC"}, {0x200, "ALLMULTI"},
	{0x1000, "MULTICAST"},
}

// netstatFlagLetters are netstat -i's Flg column: B broadcast, L loopback,
// M multicast, R running, U up.
var netstatFlagLetters = []struct {
	bit    uint32
	letter byte
}{{0x2, 'B'}, {0x8, 'L'}, {0x1000, 'M'}, {0x40, 'R'}, {0x1, 'U'}}

// The interface flags the tools test.
const (
	flagUp       = 0x1
	flagLoopback = 0x8
)

// The ICMP echo message's fields: the types for IPv4 (RFC 792) and IPv6
// (RFC 4443), and the header both share.
const (
	icmpEchoRequest  = 8
	icmpEchoReply    = 0
	icmp6EchoRequest = 128
	icmp6EchoReply   = 129
	icmpHeader       = 8
)

// The echo types of each version.
var (
	echo4 = echoKind{request: icmpEchoRequest, reply: icmpEchoReply}
	echo6 = echoKind{request: icmp6EchoRequest, reply: icmp6EchoReply}
)

// flagList is ifconfig's flags=<UP,…> list.
func flagList(flags uint32) string {
	var names []string
	for _, f := range flagNames {
		if flags&f.bit != 0 {
			names = append(names, f.name)
		}
	}
	return strings.Join(names, ",")
}

// flagLetters is netstat -i's Flg column.
func flagLetters(flags uint32) string {
	var b strings.Builder
	for _, f := range netstatFlagLetters {
		if flags&f.bit != 0 {
			b.WriteByte(f.letter)
		}
	}
	return b.String()
}

// netmask is the IPv4 mask of a prefix length: 24 is 255.255.255.0.
func netmask(bits int) netip.Addr {
	m := uint32(0)
	if bits > 0 {
		m = ^uint32(0) << (32 - min(bits, 32))
	}
	var b [4]byte
	binary.BigEndian.PutUint32(b[:], m)
	return netip.AddrFrom4(b)
}

// broadcast is an IPv4 prefix's broadcast address: the host bits all set.
func broadcast(p netip.Prefix) netip.Addr {
	a := p.Addr().As4()
	v := binary.BigEndian.Uint32(a[:]) | ^binary.BigEndian.Uint32(netmask(p.Bits()).AsSlice())
	binary.BigEndian.PutUint32(a[:], v)
	return netip.AddrFrom4(a)
}

// humanBytes is ifconfig's size in parentheses: 9292 is "9.0 KiB".
func humanBytes(n uint64) string {
	units := []string{"B", "KiB", "MiB", "GiB", "TiB"}
	v, u := float64(n), 0
	for v >= 1024 && u < len(units)-1 {
		v /= 1024
		u++
	}
	return fmt.Sprintf("%.1f %s", v, units[u])
}

// endpoint is netstat's address: "0.0.0.0:22", ":::22", a port of 0 as *.
func endpoint(ap netip.AddrPort) string {
	port := "*"
	if ap.Port() != 0 {
		port = fmt.Sprint(ap.Port())
	}
	return ap.Addr().String() + ":" + port
}

// echoRequest is an ICMP echo request with seq and size bytes of data in
// iputils' pattern (0x10, 0x11, …). The identifier and checksum are left 0:
// the kernel writes them.
func echoRequest(seq uint16, size int, kind echoKind) []byte {
	msg := make([]byte, icmpHeader+size)
	msg[0] = kind.request
	binary.BigEndian.PutUint16(msg[6:], seq)
	for i := range size {
		msg[icmpHeader+i] = byte(0x10 + i)
	}
	return msg
}

// echoReplySeq is an echo reply's sequence number, and whether msg is one
// of kind's version.
func echoReplySeq(msg []byte, kind echoKind) (uint16, bool) {
	if len(msg) < icmpHeader || msg[0] != kind.reply {
		return 0, false
	}
	return binary.BigEndian.Uint16(msg[6:]), true
}

// sameData is whether a reply carries back the data that was sent.
func sameData(sent, got []byte) bool {
	return len(sent) == len(got) && string(sent[icmpHeader:]) == string(got[icmpHeader:])
}

// lossPercent is the share of requests that got no reply, rounded down as
// iputils prints it.
func lossPercent(sent, received int) int {
	if sent == 0 {
		return 0
	}
	return (sent - received) * 100 / sent
}

// summarize is min, average, max and mean deviation of the round trips.
func summarize(rtts []time.Duration) rttSummary {
	if len(rtts) == 0 {
		return rttSummary{}
	}
	s := rttSummary{min: rtts[0], max: rtts[0]}
	var sum, sumSq float64
	for _, r := range rtts {
		s.min, s.max = min(s.min, r), max(s.max, r)
		sum += float64(r)
		sumSq += float64(r) * float64(r)
	}
	mean := sum / float64(len(rtts))
	s.avg = time.Duration(mean)
	s.mdev = time.Duration(math.Sqrt(max(sumSq/float64(len(rtts))-mean*mean, 0)))
	return s
}

// millis is a duration as iputils prints round trips: milliseconds, three
// decimals.
func millis(d time.Duration) string {
	return fmt.Sprintf("%.3f", float64(d)/float64(time.Millisecond))
}

// echoKindOf is the echo types for an address's version.
func echoKindOf(a netip.Addr) echoKind {
	if a.Is6() {
		return echo6
	}
	return echo4
}

// familyOf is an address's family.
func familyOf(a netip.Addr) Family {
	if a.Is6() {
		return IPv6
	}
	return IPv4
}

// sameHost is whether two addresses are one host, ignoring a zone: a reply
// to fe80::1%eth0 comes from fe80::1, which is the host asked.
func sameHost(a, b netip.Addr) bool {
	return a.WithZone("") == b.WithZone("")
}

// isExpected is whether reply answers want: the echo reply of want's
// version, with its sequence number, from the host pinged.
func isExpected(want expectedReply, reply EchoReply) bool {
	seq, ok := echoReplySeq(reply.Msg, want.kind)
	return ok && seq == want.seq && sameHost(reply.From, want.from)
}

// chosenFamily is the family -4 and -6 ask for; AnyFamily for neither,
// bothFamilies (refused) for both.
func chosenFamily(only4, only6 bool) Family {
	switch {
	case only4 && only6:
		return bothFamilies
	case only4:
		return IPv4
	case only6:
		return IPv6
	}
	return AnyFamily
}

// programColumn is netstat -p's "PID/Program name" for a socket: "-" when
// nobody is known to hold it (the kernel's own ports, or an inode of 0).
func programColumn(owners map[uint64]netinfo.Process, inode uint64) string {
	p, ok := owners[inode]
	if inode == 0 || !ok {
		return "-"
	}
	return fmt.Sprintf("%d/%s", p.PID, p.Name)
}

// parseIfconfigChange reads what follows the interface name: "up", "down",
// an address with an optional "netmask M", or address/len. 0.0.0.0 asks for
// the address to be taken away, as net-tools reads it.
func parseIfconfigChange(words []string) (ifconfigChange, error) {
	switch {
	case len(words) == 1 && words[0] == "up":
		return ifconfigChange{up: true}, nil
	case len(words) == 1 && words[0] == "down":
		return ifconfigChange{}, errCannotDown
	case len(words) == 1 || (len(words) == 3 && words[1] == "netmask"):
		mask := ""
		if len(words) == 3 {
			mask = words[2]
		}
		p, err := parsePrefix(words[0], mask)
		return ifconfigChange{addr: p, clear: err == nil && p.Addr().IsUnspecified()}, err
	}
	return ifconfigChange{}, errNotSupported
}

// parsePrefix is an IPv4 address with its prefix: "a.b.c.d/len", or
// "a.b.c.d" with a netmask, or without one its class's mask (A /8, B /16,
// C /24), as net-tools defaults it.
func parsePrefix(addr, mask string) (netip.Prefix, error) {
	if strings.Contains(addr, "/") {
		p, err := netip.ParsePrefix(addr)
		if err != nil || !p.Addr().Is4() || mask != "" {
			return netip.Prefix{}, badValue(errBadAddress, addr)
		}
		return p, nil
	}
	a, err := netip.ParseAddr(addr)
	if err != nil || !a.Is4() {
		return netip.Prefix{}, badValue(errBadAddress, addr)
	}
	bits, err := maskBits(mask, a)
	if err != nil {
		return netip.Prefix{}, err
	}
	return netip.PrefixFrom(a, bits), nil
}

// maskBits is a dotted netmask's prefix length; for no mask, a's class's.
func maskBits(mask string, a netip.Addr) (int, error) {
	if mask == "" {
		return classBits(a), nil
	}
	m, err := netip.ParseAddr(mask)
	if err != nil || !m.Is4() {
		return 0, badValue(errBadNetmask, mask)
	}
	v := binary.BigEndian.Uint32(m.AsSlice())
	ones := bits.OnesCount32(v)
	if v != ^uint32(0)<<(32-ones) {
		return 0, badValue(errBadNetmask, mask)
	}
	return ones, nil
}

// classBits is an address's classful prefix length: 8, 16 or 24.
func classBits(a netip.Addr) int {
	switch first := a.As4()[0]; {
	case first < 128:
		return 8
	case first < 192:
		return 16
	}
	return 24
}

// routeOptionNames are the options route add|del takes after the target,
// each with a value; gateway is gw's long name.
var routeOptionNames = map[string]string{"netmask": "netmask", "gw": "gw", "gateway": "gw", "dev": "dev"}

// parseRouteChange reads route add|del: the target (default, -net N[/len],
// -host H, or a bare address, which is a host), then netmask, gw and dev in
// any order.
func parseRouteChange(words []string) (routeChange, error) {
	if len(words) < 2 || (words[0] != "add" && words[0] != "del") {
		return routeChange{}, errBadRoute
	}
	kind, target, rest := "", words[1], words[2:]
	if target == "-net" || target == "-host" {
		if len(rest) == 0 {
			return routeChange{}, errBadRoute
		}
		kind, target, rest = target, rest[0], rest[1:]
	}
	opts, err := routeOptions(rest)
	if err != nil {
		return routeChange{}, err
	}
	dst, err := routeTarget(kind, target, opts["netmask"])
	if err != nil {
		return routeChange{}, err
	}
	gw, err := optionalAddr(opts["gw"])
	return routeChange{add: words[0] == "add", route: netinfo.Route{Dst: dst, Gateway: gw}, dev: opts["dev"]}, err
}

// routeOptions reads name/value pairs; metric (and anything unknown) is not
// something this kernel keeps.
func routeOptions(words []string) (map[string]string, error) {
	opts := map[string]string{}
	if len(words)%2 != 0 {
		return nil, errBadRoute
	}
	for i := 0; i < len(words); i += 2 {
		name, ok := routeOptionNames[words[i]]
		if !ok {
			return nil, fmt.Errorf("%w: %s", errNotSupported, words[i])
		}
		opts[name] = words[i+1]
	}
	return opts, nil
}

// routeTarget is the destination prefix: 0.0.0.0/0 for default, a network
// for -net (masked), a /32 for a host.
func routeTarget(kind, target, mask string) (netip.Prefix, error) {
	switch {
	case target == "default" && kind == "" && mask == "":
		return netip.PrefixFrom(netip.IPv4Unspecified(), 0), nil
	case kind == "-net":
		p, err := parsePrefix(target, mask)
		return p.Masked(), err
	case mask == "" || mask == "255.255.255.255":
		return parsePrefix(target+"/32", "")
	}
	return netip.Prefix{}, errBadRoute
}

// optionalAddr is an IPv4 address, or the zero Addr for "".
func optionalAddr(s string) (netip.Addr, error) {
	if s == "" {
		return netip.Addr{}, nil
	}
	a, err := netip.ParseAddr(s)
	if err != nil || !a.Is4() {
		return netip.Addr{}, badValue(errBadAddress, s)
	}
	return a, nil
}

// indexOf is the interface index of name, from the kernel's links.
func indexOf(links []netinfo.Link, name string) (int, error) {
	for _, l := range links {
		if l.Name == name {
			return l.Index, nil
		}
	}
	return 0, fmt.Errorf("%s: %w", name, errNoSuchInterface)
}

// ipv4Of is the interface's IPv4 address, false when it has none.
func ipv4Of(addrs []netinfo.Addr, index int) (netip.Prefix, bool) {
	for _, a := range addrs {
		if a.Index == index && a.Prefix.Addr().Is4() {
			return a.Prefix, true
		}
	}
	return netip.Prefix{}, false
}

// splitAtCommand splits args at the first word that is one of commands:
// what comes before is read as options, the command and what follows it
// as its own words (route add -net …, where -net is not route's option).
func splitAtCommand(args []string, commands ...string) ([]string, []string) {
	for i, a := range args {
		if slices.Contains(commands, a) {
			return args[:i], args[i:]
		}
	}
	return args, nil
}

// badValue is err about the value given, quoted: an address or a netmask
// from the command line, which may hold anything.
func badValue(err error, value string) error {
	return fmt.Errorf("%w: %q", err, value)
}
