package netinfo

import (
	"errors"
	"net/netip"
	"testing"
)

// The board's own files (2026-12-15).
const (
	boardDev = `Inter-|   Receive                                                |  Transmit
 face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed
    lo:        0       0    0    0    0     0          0         0        0       0    0    0    0     0       0          0
  eth0:     9292      49    0    2    0     0          0         0     5782      39    0    0    0     0       0          0
`
	boardArp = `IP address       HW type     Flags       HW address            Mask     Device
192.168.86.1     0x1         0x2         80:61:5f:0e:d3:22     *        eth0
192.168.86.5     0x1         0x0         00:00:00:00:00:00     *        eth0
`
	boardTCP = `  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode
   0: 1456A8C0:0016 F256A8C0:9532 01 0000024C:00000000 00:00000000 00000000     0        0 31 1 0000000000000000
`
	boardTCP6 = `  sl  local_address                          rem_address                            st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode
   0: 00000000000000000000000000000000:0016 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 0 1 0000000000000000
   1: 0000000000000000FFFF00000100007F:1F98 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 0 1 0000000000000000
`
	boardUDP = `   sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode ref pointer drops
    0: 00000000:0007 00000000:0000 07 00000000:00000000 00:00000000 00000000     0        0 0 2 0000000000000000 0
    1: 0100007F:0035 0101A8C0:0035 01 00000000:00000020 00:00000000 00000000     0        0 0 2 0000000000000000 0
`
)

func TestParseDev(t *testing.T) {
	stats, err := ParseDev([]byte(boardDev))
	if err != nil || len(stats) != 2 {
		t.Fatalf("%v %v", stats, err)
	}
	want := DevStats{RxBytes: 9292, RxPackets: 49, RxDrop: 2, TxBytes: 5782, TxPackets: 39}
	if stats["eth0"] != want || stats["lo"] != (DevStats{}) {
		t.Fatalf("%+v", stats)
	}
	for _, bad := range []string{"eth0: 1 2 3\n", "eth0: 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 x\n"} {
		if _, err := ParseDev([]byte(bad)); !errors.Is(err, errBadLine) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func TestParseArp(t *testing.T) {
	entries, err := ParseArp([]byte(boardArp))
	if err != nil || len(entries) != 2 {
		t.Fatalf("%v %v", entries, err)
	}
	e := entries[0]
	if e.IP != netip.MustParseAddr("192.168.86.1") || e.MAC != "80:61:5f:0e:d3:22" || !e.Complete || e.Device != "eth0" || e.HWType != 1 {
		t.Fatalf("%+v", e)
	}
	if entries[1].Complete {
		t.Fatal("an incomplete entry read as complete")
	}
	for _, bad := range []string{"h\n1.2.3.4 0x1 0x2 aa\n", "h\nnot-an-ip 0x1 0x2 aa * eth0\n", "h\n1.2.3.4 zz 0x2 aa * eth0\n"} {
		if _, err := ParseArp([]byte(bad)); !errors.Is(err, errBadLine) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func TestParseSockets(t *testing.T) {
	tcp, err := ParseSockets([]byte(boardTCP), "tcp")
	if err != nil || len(tcp) != 1 {
		t.Fatalf("%v %v", tcp, err)
	}
	if tcp[0].Local != netip.MustParseAddrPort("192.168.86.20:22") || tcp[0].Remote != netip.MustParseAddrPort("192.168.86.242:38194") ||
		tcp[0].State != "ESTABLISHED" || tcp[0].TxQueue != 0x24c || tcp[0].Inode != 31 {
		t.Fatalf("%+v", tcp[0])
	}
	tcp6, err := ParseSockets([]byte(boardTCP6), "tcp6")
	if err != nil || len(tcp6) != 2 || tcp6[0].Local != netip.MustParseAddrPort("[::]:22") || tcp6[0].State != "LISTEN" {
		t.Fatalf("%+v %v", tcp6, err)
	}
	if tcp6[1].Local.Addr() != netip.MustParseAddr("::ffff:127.0.0.1") {
		t.Fatalf("mapped: %v", tcp6[1].Local)
	}
	udp, err := ParseSockets([]byte(boardUDP), "udp")
	if err != nil || len(udp) != 2 || udp[0].State != "" || udp[1].State != "ESTABLISHED" || udp[1].RxQueue != 0x20 {
		t.Fatalf("%+v %v", udp, err)
	}
}

func TestParseSocketsRefusesMalformedLines(t *testing.T) {
	header := "sl local rem st q\n"
	for _, bad := range []string{
		"0: 0100007F:0016\n", "0: 0100007:0016 00000000:0000 0A 0:0\n", "0: 0100007F:XYZW 00000000:0000 0A 0:0\n",
		"0: 0100007F:0016 00000000:0000 0A zz:0\n", "0: 0100007F0016 00000000:0000 0A 0:0\n", "0: GG00007F:0016 00000000:0000 0A 0:0\n",
		"0: 0100007F:0016 0000000:0000 0A 0:0\n",
		"0: 0100007F:0016 00000000:0000 0A 0:0 00:0 0 0 0 ino\n",
	} {
		if _, err := ParseSockets([]byte(header+bad), "tcp"); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestStateName(t *testing.T) {
	cases := map[[2]string]string{
		{"tcp", "0A"}: "LISTEN", {"tcp", "0a"}: "LISTEN", {"tcp6", "06"}: "TIME_WAIT", {"tcp", "FF"}: "UNKNOWN",
		{"udp", "07"}: "", {"udp6", "01"}: "ESTABLISHED",
	}
	for in, want := range cases {
		if got := stateName(in[0], in[1]); got != want {
			t.Errorf("%v: %q", in, got)
		}
	}
}

func TestParseNumbersAndQueues(t *testing.T) {
	if n, err := parseNumbers([]string{"1", "2", "3"}, 2); err != nil || len(n) != 2 || n[1] != 2 {
		t.Errorf("%v %v", n, err)
	}
	if _, err := parseNumbers([]string{"1"}, 2); err == nil {
		t.Error("short accepted")
	}
	if tx, rx, err := parseQueues("10:20"); err != nil || tx != 16 || rx != 32 {
		t.Errorf("%d %d %v", tx, rx, err)
	}
	if _, _, err := parseQueues("10"); err == nil {
		t.Error("no colon accepted")
	}
}

func TestDataLines(t *testing.T) {
	if got := dataLines([]byte("a\n\n  b \n")); len(got) != 2 || got[1] != "b" {
		t.Fatalf("%q", got)
	}
}

func BenchmarkParseHexAddrPort(b *testing.B) {
	for b.Loop() {
		_, _ = parseHexAddrPort("0000000000000000FFFF00000100007F:1F98")
	}
}

func BenchmarkParseNumbers(b *testing.B) {
	f := []string{"9292", "49", "0", "2", "0", "0", "0", "0", "5782", "39", "0", "0", "0", "0", "0", "0"}
	for b.Loop() {
		_, _ = parseNumbers(f, devFields)
	}
}

func BenchmarkParseQueues(b *testing.B) {
	for b.Loop() {
		_, _, _ = parseQueues("0000024C:00000000")
	}
}

func BenchmarkStateName(b *testing.B) {
	for b.Loop() {
		stateName("tcp", "0A")
	}
}

func BenchmarkDataLines(b *testing.B) {
	for b.Loop() {
		dataLines([]byte(boardTCP6))
	}
}

func TestInodeField(t *testing.T) {
	if n, err := inodeField([]string{"0:", "a", "b", "0A", "0:0"}); err != nil || n != 0 {
		t.Errorf("short line: %d %v", n, err)
	}
	f := []string{"0:", "a", "b", "0A", "0:0", "00:0", "0", "0", "0", "4242"}
	if n, err := inodeField(f); err != nil || n != 4242 {
		t.Errorf("inode: %d %v", n, err)
	}
	f[inodeColumn] = "x"
	if _, err := inodeField(f); !errors.Is(err, errBadLine) {
		t.Errorf("bad inode: %v", err)
	}
}

func TestParseSocketList(t *testing.T) {
	got := ParseSocketList([]byte("12\n\nnot-a-number\n0\n7\n"))
	if len(got) != 2 || got[0] != 12 || got[1] != 7 {
		t.Fatalf("%v", got)
	}
	if ParseSocketList(nil) != nil {
		t.Fatal("an empty file listed sockets")
	}
}

func TestSocketLinkInode(t *testing.T) {
	if n, ok := SocketLinkInode("socket:[123]"); !ok || n != 123 {
		t.Errorf("%d %v", n, ok)
	}
	for _, link := range []string{"/dev/null", "socket:[123", "socket:[]", "socket:[x]", "pipe:[5]", "socket:[0]"} {
		if _, ok := SocketLinkInode(link); ok {
			t.Errorf("%q read as a socket", link)
		}
	}
}

func BenchmarkInodeField(b *testing.B) {
	f := []string{"0:", "a", "b", "0A", "0:0", "00:0", "0", "0", "0", "4242"}
	for b.Loop() {
		_, _ = inodeField(f)
	}
}

func BenchmarkParseSocketList(b *testing.B) {
	data := []byte("12\n7\n99\n")
	for b.Loop() {
		ParseSocketList(data)
	}
}

func BenchmarkSocketLinkInode(b *testing.B) {
	for b.Loop() {
		SocketLinkInode("socket:[123456]")
	}
}
