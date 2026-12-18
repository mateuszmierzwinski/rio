package nettools

import (
	"context"
	"errors"
	"fmt"
	"net"
	"net/netip"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// fakeSystem is the board's network as the kernel reported it on 2026-12-15.
type fakeSystem struct {
	err       error
	ownersErr error
	sockets   map[string][]netinfo.Socket
}

func (f fakeSystem) Links() ([]netinfo.Link, error) {
	mac, _ := net.ParseMAC("6c:cf:39:00:5b:2e")
	return []netinfo.Link{
		{Index: 2, Name: "eth0", Flags: 0x1043, MTU: 1500, MAC: mac, Type: 1},
		{Index: 1, Name: "lo", Flags: 0x10049, MTU: 65536, Type: 772}, // with LOWER_UP, as Linux reports
	}, f.err
}

func (f fakeSystem) Addrs() ([]netinfo.Addr, error) {
	return []netinfo.Addr{
		{Index: 1, Prefix: netip.MustParsePrefix("127.0.0.1/8"), Scope: 254},
		{Index: 2, Prefix: netip.MustParsePrefix("192.168.86.20/24")},
		{Index: 2, Prefix: netip.MustParsePrefix("fe80::6ecf:39ff:fe00:5b2e/64"), Scope: 253},
	}, f.err
}

func (f fakeSystem) Routes() ([]netinfo.Route, error) {
	return []netinfo.Route{
		{Dst: netip.MustParsePrefix("192.168.86.0/24"), OutIndex: 2},
		{Dst: netip.MustParsePrefix("0.0.0.0/0"), Gateway: netip.MustParseAddr("192.168.86.1"), OutIndex: 2},
		{Dst: netip.MustParsePrefix("10.1.2.3/32"), Gateway: netip.MustParseAddr("192.168.86.9"), OutIndex: 2},
	}, f.err
}

func (f fakeSystem) DevStats() (map[string]netinfo.DevStats, error) {
	return map[string]netinfo.DevStats{
		"eth0": {RxBytes: 9292, RxPackets: 49, RxDrop: 2, TxBytes: 5782, TxPackets: 39},
		"lo":   {RxBytes: 120, RxPackets: 2, TxBytes: 120, TxPackets: 2},
	}, f.err
}

func (f fakeSystem) Arp() ([]netinfo.ArpEntry, error) {
	return []netinfo.ArpEntry{
		{IP: netip.MustParseAddr("192.168.86.1"), HWType: 1, Flags: 2, MAC: "80:61:5f:0e:d3:22", Device: "eth0", Complete: true},
		{IP: netip.MustParseAddr("192.168.86.5"), HWType: 1, MAC: "00:00:00:00:00:00", Device: "eth0"},
	}, f.err
}

func (f fakeSystem) Sockets(proto string) ([]netinfo.Socket, error) {
	return f.sockets[proto], f.err
}

// SocketOwners is sshd holding its listener and its connection, statsd its
// listener; the echo service is the kernel's own. ownersErr fails it alone.
func (f fakeSystem) SocketOwners() (map[uint64]netinfo.Process, error) {
	if f.ownersErr != nil {
		return nil, f.ownersErr
	}
	return map[uint64]netinfo.Process{3: {PID: 120, Name: "sshd"}, 5: {PID: 120, Name: "sshd"},
		4: {PID: 131, Name: "statsd"}}, f.err
}

// boardSockets is the board's tables: sshd and statsd listening (IPv6
// wildcard), one SSH connection, the kernel's UDP echo service.
var boardSockets = map[string][]netinfo.Socket{
	"tcp": {{Proto: "tcp", Local: netip.MustParseAddrPort("192.168.86.20:22"),
		Remote: netip.MustParseAddrPort("192.168.86.242:38194"), State: "ESTABLISHED", TxQueue: 588, Inode: 5}},
	"tcp6": {
		{Proto: "tcp6", Local: netip.MustParseAddrPort("[::]:22"), Remote: netip.MustParseAddrPort("[::]:0"), State: "LISTEN", Inode: 3},
		{Proto: "tcp6", Local: netip.MustParseAddrPort("[::]:8088"), Remote: netip.MustParseAddrPort("[::]:0"), State: "LISTEN", Inode: 4},
	},
	"udp": {{Proto: "udp", Local: netip.MustParseAddrPort("0.0.0.0:7"), Remote: netip.MustParseAddrPort("0.0.0.0:0")}},
}

// fakeClock moves only when the code under test waits.
type fakeClock struct{ now time.Time }

func (c *fakeClock) Now() time.Time { return c.now }

func (c *fakeClock) Sleep(ctx context.Context, d time.Duration) {
	if d > 0 && ctx.Err() == nil {
		c.now = c.now.Add(d)
	}
}

// fakeConn answers each request after rtt, except the sequence numbers in
// lost; corrupt replies with other data, from replies from another host.
type fakeConn struct {
	clock    *fakeClock
	rtt      time.Duration
	lost     map[uint16]bool
	corrupt  bool
	from     netip.Addr
	ttl      int // each reply's TTL; -1: the kernel does not say
	family   Family
	pending  []byte
	sent     [][]byte
	sendErr  error
	closed   bool
	cancel   context.CancelFunc // called at this request number, as ^C
	cancelAt int
}

func (c *fakeConn) Send(_ netip.Addr, msg []byte) error {
	c.sent = append(c.sent, append([]byte(nil), msg...))
	if c.cancel != nil && len(c.sent) == c.cancelAt {
		c.cancel()
	}
	if c.sendErr != nil {
		return c.sendErr
	}
	seq, _ := echoReplySeqOf(msg)
	if !c.lost[seq] {
		c.pending = append([]byte(nil), msg...)
		c.pending[0] = replyTypeFor(msg[0])
		if c.corrupt {
			c.pending[len(c.pending)-1] ^= 0xff
		}
	}
	return nil
}

// echoReplySeqOf is a request's sequence number.
func echoReplySeqOf(msg []byte) (uint16, bool) {
	return uint16(msg[6])<<8 | uint16(msg[7]), true
}

// replyTypeFor is the echo reply type answering a request type.
func replyTypeFor(request byte) byte {
	if request == icmp6EchoRequest {
		return icmp6EchoReply
	}
	return icmpEchoReply
}

func (c *fakeConn) Receive(wait time.Duration) (EchoReply, error) {
	if c.pending == nil || c.rtt > wait {
		c.clock.now = c.clock.now.Add(wait)
		return EchoReply{}, ErrNoReply
	}
	c.clock.now = c.clock.now.Add(c.rtt)
	reply := c.pending
	c.pending = nil
	return EchoReply{From: c.from, Msg: reply, TTL: c.ttl}, nil
}

func (c *fakeConn) Close() error {
	c.closed = true
	return nil
}

// fakePinger resolves names from a table.
type fakePinger struct {
	conn    *fakeConn
	openErr error
}

var (
	errUnknownHost = errors.New("name or service not known")
	errWrongFamily = errors.New("address family for hostname not supported")
)

func (p fakePinger) Open(family Family) (EchoConn, error) {
	if p.openErr != nil {
		return nil, p.openErr
	}
	p.conn.family = family
	return p.conn, nil
}

func (p fakePinger) Resolve(_ context.Context, host string, family Family) (netip.Addr, error) {
	a, err := netip.ParseAddr(host)
	if host == "gateway" {
		a, err = netip.MustParseAddr("192.168.86.1"), nil
	}
	if err != nil {
		return netip.Addr{}, errUnknownHost
	}
	if family != AnyFamily && familyOf(a) != family {
		return netip.Addr{}, errWrongFamily
	}
	return a, nil
}

// runTool runs one tool by name over the fakes and returns its output.
func runTool(sys System, p Pinger, c Clock, name string, args ...string) (string, string, int) {
	return runChange(sys, &fakeChanger{}, p, c, name, args...)
}

// runChange is runTool with the changer given.
func runChange(sys System, ch Changer, p Pinger, c Clock, name string, args ...string) (string, string, int) {
	var out, errOut strings.Builder
	st := New(sys, ch, p, c)[name].Run(context.Background(), args, &out, &errOut)
	return out.String(), errOut.String(), st
}

// fakeChanger records the changes asked for; err refuses them all.
type fakeChanger struct {
	calls []string
	err   error
}

func (c *fakeChanger) record(call string) error {
	c.calls = append(c.calls, call)
	return c.err
}

func (c *fakeChanger) SetAddr(index int, p netip.Prefix) error {
	return c.record(fmt.Sprintf("set %d %s", index, p))
}

func (c *fakeChanger) DelAddr(index int, p netip.Prefix) error {
	return c.record(fmt.Sprintf("del %d %s", index, p))
}

func (c *fakeChanger) AddRoute(r netinfo.Route) error {
	return c.record(fmt.Sprintf("add %s via %s dev %d", r.Dst, r.Gateway, r.OutIndex))
}

func (c *fakeChanger) DelRoute(r netinfo.Route) error {
	return c.record(fmt.Sprintf("del %s via %s dev %d", r.Dst, r.Gateway, r.OutIndex))
}
