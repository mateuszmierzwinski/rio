package netos

import (
	"context"
	"errors"
	"net/netip"
	"os"
	"path/filepath"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

// The host's own kernel answers: every Linux has lo and /proc/net.
func TestSystemReadsTheRunningKernel(t *testing.T) {
	sys := NewSystem()
	links, err := sys.Links()
	if err != nil || len(links) == 0 {
		t.Skipf("no netlink here: %v", err)
	}
	if _, err := sys.Addrs(); err != nil {
		t.Errorf("addrs: %v", err)
	}
	if _, err := sys.Routes(); err != nil {
		t.Errorf("routes: %v", err)
	}
	if stats, err := sys.DevStats(); err != nil || len(stats) == 0 {
		t.Errorf("dev: %v", err)
	}
	if _, err := sys.Sockets("tcp"); err != nil {
		t.Errorf("tcp: %v", err)
	}
}

func TestSystemReadsOnlyTheFourTables(t *testing.T) {
	if _, err := NewSystem().Sockets("../../etc/passwd"); !errors.Is(err, errUnknownTable) {
		t.Fatalf("%v", err)
	}
}

func TestSystemFilesFromARoot(t *testing.T) {
	root := t.TempDir()
	write := func(name, text string) {
		if err := os.WriteFile(filepath.Join(root, name), []byte(text), 0o600); err != nil {
			t.Fatal(err)
		}
	}
	write("arp", "IP address HW type Flags HW address Mask Device\n10.0.0.1 0x1 0x2 aa:bb:cc:dd:ee:ff * eth0\n")
	write("udp", "sl local rem st q\n0: 00000000:0007 00000000:0000 07 00000000:00000000\n")
	s := system{root: root}
	if e, err := s.Arp(); err != nil || len(e) != 1 || e[0].IP != netip.MustParseAddr("10.0.0.1") {
		t.Errorf("arp: %v %v", e, err)
	}
	if socks, err := s.Sockets("udp"); err != nil || len(socks) != 1 {
		t.Errorf("udp: %v %v", socks, err)
	}
	if socks, err := s.Sockets("udp6"); err != nil || socks != nil {
		t.Errorf("a missing table is empty: %v %v", socks, err)
	}
	if _, err := s.DevStats(); err == nil {
		t.Error("a missing dev was not reported")
	}
}

func TestResolveLiterals(t *testing.T) {
	p, ctx := NewPinger(), context.Background()
	if a, err := p.Resolve(ctx, "127.0.0.1", nettools.AnyFamily); err != nil || a != netip.MustParseAddr("127.0.0.1") {
		t.Errorf("%v %v", a, err)
	}
	if a, err := p.Resolve(ctx, "::ffff:10.0.0.1", nettools.IPv4); err != nil || a != netip.MustParseAddr("10.0.0.1") {
		t.Errorf("mapped: %v %v", a, err)
	}
	if a, err := p.Resolve(ctx, "fe80::1%eth0", nettools.AnyFamily); err != nil || a != netip.MustParseAddr("fe80::1%eth0") {
		t.Errorf("link-local: %v %v", a, err)
	}
	if _, err := p.Resolve(ctx, "::1", nettools.IPv4); !errors.Is(err, errNotIPv4) {
		t.Errorf("-4 with ::1: %v", err)
	}
	if _, err := p.Resolve(ctx, "10.0.0.1", nettools.IPv6); !errors.Is(err, errNotIPv6) {
		t.Errorf("-6 with 10.0.0.1: %v", err)
	}
}

// A real ping socket on the host, to its loopback, where the host allows
// ping sockets (net.ipv4.ping_group_range).
func TestPingSocketOnLoopback(t *testing.T) {
	pingLoopback(t, nettools.IPv4, "127.0.0.1", []byte{8, 0, 0, 0, 0, 0, 0, 1, 'h', 'i'}, 0)
}

// The same over IPv6 to ::1, where the host has it; minikern reaches the
// link only, so on the board the send is refused and the test skips.
func TestPing6SocketOnLoopback(t *testing.T) {
	pingLoopback(t, nettools.IPv6, "::1", []byte{128, 0, 0, 0, 0, 0, 0, 1, 'h', 'i'}, 129)
}

// pingLoopback sends msg to dst and expects the reply type back, with a TTL.
func pingLoopback(t *testing.T, family nettools.Family, dst string, msg []byte, replyType byte) {
	conn, err := NewPinger().Open(family)
	if err != nil {
		t.Skipf("no ping sockets here: %v", err)
	}
	defer func() { _ = conn.Close() }()
	if err := conn.Send(netip.MustParseAddr(dst), msg); err != nil {
		t.Skipf("send refused here: %v", err)
	}
	r, err := conn.Receive(2 * time.Second)
	if err != nil || r.From != netip.MustParseAddr(dst) || len(r.Msg) != len(msg) || r.Msg[0] != replyType || r.Msg[7] != 1 {
		t.Fatalf("%+v %v", r, err)
	}
	if r.TTL <= 0 || r.TTL > 255 {
		t.Fatalf("TTL %d: IP_RECVTTL / IPV6_RECVHOPLIMIT gave nothing", r.TTL)
	}
	if _, err := conn.Receive(50 * time.Millisecond); !errors.Is(err, nettools.ErrNoReply) {
		t.Fatalf("nothing more: %v", err)
	}
}

func TestClockSleepEndsWithItsContext(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	start := time.Now()
	NewClock().Sleep(ctx, time.Minute)
	NewClock().Sleep(context.Background(), -1)
	if time.Since(start) > time.Second {
		t.Fatal("Sleep ignored its context")
	}
}
