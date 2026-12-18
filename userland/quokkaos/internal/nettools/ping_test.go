package nettools

import (
	"context"
	"errors"
	"net/netip"
	"strings"
	"testing"
	"time"
)

// pingWith runs ping against conn with a clock starting at zero.
func pingWith(conn *fakeConn, args ...string) (string, string, int) {
	clock := &fakeClock{now: time.Unix(0, 0)}
	conn.clock = clock
	if !conn.from.IsValid() {
		conn.from = netip.MustParseAddr("192.168.86.1")
	}
	if conn.ttl == 0 {
		conn.ttl = 64
	}
	return runTool(nil, fakePinger{conn: conn}, clock, "ping", args...)
}

func TestPingCountsRepliesAndSummarises(t *testing.T) {
	conn := &fakeConn{rtt: 500 * time.Microsecond}
	out, _, st := pingWith(conn, "-c", "3", "192.168.86.1")
	want := `PING 192.168.86.1 (192.168.86.1) 56(84) bytes of data.
64 bytes from 192.168.86.1: icmp_seq=1 ttl=64 time=0.500 ms
64 bytes from 192.168.86.1: icmp_seq=2 ttl=64 time=0.500 ms
64 bytes from 192.168.86.1: icmp_seq=3 ttl=64 time=0.500 ms

--- 192.168.86.1 ping statistics ---
3 packets transmitted, 3 received, 0% packet loss, time 2000ms
rtt min/avg/max/mdev = 0.500/0.500/0.500/0.000 ms
`
	if st != 0 || out != want {
		t.Fatalf("status %d:\n%s", st, out)
	}
	if !conn.closed || len(conn.sent) != 3 || conn.sent[2][7] != 3 || conn.sent[0][0] != icmpEchoRequest || len(conn.sent[0]) != 64 {
		t.Fatalf("sent %d, closed %v", len(conn.sent), conn.closed)
	}
}

func TestPingLossAndNames(t *testing.T) {
	conn := &fakeConn{rtt: time.Millisecond, lost: map[uint16]bool{2: true}}
	out, _, st := pingWith(conn, "gateway", "-c4", "-q")
	if st != 0 || strings.Contains(out, "icmp_seq") || !strings.HasPrefix(out, "PING gateway (192.168.86.1) 56(84)") ||
		!strings.Contains(out, "4 packets transmitted, 3 received, 25% packet loss") {
		t.Fatalf("%d:\n%s", st, out)
	}
	conn = &fakeConn{rtt: time.Millisecond, lost: map[uint16]bool{1: true, 2: true}}
	out, _, st = pingWith(conn, "-c", "2", "-W", "0.5", "192.168.86.1")
	if st != 1 || !strings.Contains(out, "100% packet loss") || strings.Contains(out, "rtt") {
		t.Fatalf("all lost: %d\n%s", st, out)
	}
}

func TestPingIgnoresRepliesFromElsewhereAndFlagsBadData(t *testing.T) {
	out, _, st := pingWith(&fakeConn{rtt: time.Millisecond, from: netip.MustParseAddr("10.9.9.9")}, "-c", "1", "192.168.86.1")
	if st != 1 || strings.Contains(out, "bytes from") {
		t.Fatalf("a stranger's reply counted: %d\n%s", st, out)
	}
	out, _, st = pingWith(&fakeConn{rtt: time.Millisecond, corrupt: true}, "-c", "1", "-s", "16", "192.168.86.1")
	if st != 0 || !strings.Contains(out, "24 bytes from 192.168.86.1: icmp_seq=1 ttl=64 time=1.000 ms (BAD DATA)") ||
		!strings.Contains(out, "1 received, 1 corrupted") {
		t.Fatalf("bad data:\n%s", out)
	}
}

func TestPingStopsAtInterrupt(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	clock := &fakeClock{now: time.Unix(0, 0)}
	conn := &fakeConn{clock: clock, rtt: time.Millisecond, from: netip.MustParseAddr("192.168.86.1"), cancel: cancel, cancelAt: 3}
	var out, errOut strings.Builder
	st := New(nil, nil, fakePinger{conn: conn}, clock)["ping"].Run(ctx, []string{"192.168.86.1"}, &out, &errOut)
	if len(conn.sent) != 3 || !strings.Contains(out.String(), "3 packets transmitted, 2 received") || st != 0 {
		t.Fatalf("%d sent, status %d:\n%s", len(conn.sent), st, out.String())
	}
}

func TestPingRefusals(t *testing.T) {
	cases := map[string][]string{
		"usage":            {},
		"cannot flood":     {"-i", "0.1", "h"},
		"invalid -s value": {"-s", "1473", "h"},
		"invalid -c value": {"-c", "-1", "h"},
		"invalid -W value": {"-W", "0", "h"},
	}
	for want, args := range cases {
		if _, errOut, st := pingWith(&fakeConn{}, args...); st != 2 || !strings.Contains(errOut, want) {
			t.Errorf("%v: %d %q", args, st, errOut)
		}
	}
	if _, errOut, st := pingWith(&fakeConn{}, "nowhere.invalid"); st != 2 || !strings.Contains(errOut, "nowhere.invalid: name or service not known") {
		t.Errorf("unknown host: %d %q", st, errOut)
	}
	var out, errOut strings.Builder
	clock := &fakeClock{}
	st := New(nil, nil, fakePinger{openErr: errors.New("permission denied")}, clock)["ping"].Run(context.Background(), []string{"1.2.3.4"}, &out, &errOut)
	if st != 1 || !strings.Contains(errOut.String(), "ping: socket: permission denied") {
		t.Errorf("socket: %d %q", st, errOut.String())
	}
	_, errOut2, st := pingWith(&fakeConn{sendErr: errors.New("network unreachable")}, "-c", "1", "1.2.3.4")
	if st != 1 || !strings.Contains(errOut2, "ping: sendmsg: network unreachable") {
		t.Errorf("send: %d %q", st, errOut2)
	}
}

func TestPingOverIPv6(t *testing.T) {
	conn := &fakeConn{rtt: 250 * time.Microsecond, ttl: 63, from: netip.MustParseAddr("fe80::1")}
	out, _, st := pingWith(conn, "-6", "-c", "1", "fe80::1%eth0")
	want := `PING fe80::1%eth0 (fe80::1%eth0) 56 data bytes
64 bytes from fe80::1%eth0: icmp_seq=1 ttl=63 time=0.250 ms
`
	if st != 0 || !strings.HasPrefix(out, want) || conn.family != IPv6 || conn.sent[0][0] != icmp6EchoRequest {
		t.Fatalf("status %d, family %d:\n%s", st, conn.family, out)
	}
}

func TestPingOmitsAnUnknownTTL(t *testing.T) {
	out, _, st := pingWith(&fakeConn{rtt: time.Millisecond, ttl: -1}, "-c", "1", "192.168.86.1")
	if st != 0 || !strings.Contains(out, "icmp_seq=1 time=1.000 ms") {
		t.Fatalf("status %d:\n%s", st, out)
	}
}

func TestPingFamilyRefusals(t *testing.T) {
	if _, errOut, st := pingWith(&fakeConn{}, "-4", "-6", "h"); st != 2 || !strings.Contains(errOut, "only one -4 or -6") {
		t.Errorf("-4 -6: %d %q", st, errOut)
	}
	if _, errOut, st := pingWith(&fakeConn{}, "-6", "192.168.86.1"); st != 2 || !strings.Contains(errOut, "not supported") {
		t.Errorf("-6 with an IPv4 address: %d %q", st, errOut)
	}
	conn := &fakeConn{rtt: time.Millisecond, from: netip.MustParseAddr("192.168.86.1")}
	if _, _, st := pingWith(conn, "-4", "-c", "1", "gateway"); st != 0 || conn.family != IPv4 {
		t.Errorf("-4: %d, family %d", st, conn.family)
	}
}
