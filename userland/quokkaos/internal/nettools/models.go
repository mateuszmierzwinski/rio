package nettools

import (
	"net/netip"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// iface is one interface with everything ifconfig and netstat -i show.
type iface struct {
	link  netinfo.Link
	addrs []netinfo.Addr
	stats netinfo.DevStats
}

// netstatOptions is what netstat was asked for.
type netstatOptions struct {
	tcp, udp, listening, all, numeric, programs, routes, interfaces bool
}

// ifconfigChange is what `ifconfig <if> ...` asks: an address to set, the
// address to clear (0.0.0.0), or "up" (already so).
type ifconfigChange struct {
	addr  netip.Prefix
	clear bool
	up    bool
}

// routeChange is `route add|del ...`: the route, and the interface named by
// dev ("" when none was).
type routeChange struct {
	add   bool
	route netinfo.Route
	dev   string
}

// pingOptions is what ping was asked for.
type pingOptions struct {
	count    int           // 0: until ^C
	interval time.Duration // between requests
	timeout  time.Duration // how long to wait for each reply
	size     int           // data bytes after the 8-byte header
	quiet    bool
	family   Family // -4 or -6; AnyFamily lets the address decide
	host     string
	dst      netip.Addr
}

// pingStats is what a ping run measured.
type pingStats struct {
	sent, received, corrupted int
	rtts                      []time.Duration
	started                   time.Time
}

// rttSummary is the last line of a ping run.
type rttSummary struct {
	min, avg, max, mdev time.Duration
}

// expectedReply is the echo reply ping is waiting for.
type expectedReply struct {
	seq      uint16
	from     netip.Addr
	kind     echoKind
	deadline time.Time
}

// pingReply is one reply line.
type pingReply struct {
	seq    uint16
	bytes  int
	ttl    int // -1: the kernel did not say
	rtt    time.Duration
	intact bool
}

// Family is which IP version ping uses.
type Family int

// The families ping can be asked for.
const (
	AnyFamily Family = 0
	IPv4      Family = 4
	IPv6      Family = 6
	// bothFamilies is -4 and -6 together, which ping refuses.
	bothFamilies Family = -1
)

// EchoReply is one echo reply as the socket gave it.
type EchoReply struct {
	From netip.Addr // the sender, without a zone
	Msg  []byte     // the ICMP message, header first
	TTL  int        // the TTL or hop limit it arrived with; -1 when unknown
}

// echoKind is the request and reply types of one ICMP version.
type echoKind struct {
	request, reply byte
}
