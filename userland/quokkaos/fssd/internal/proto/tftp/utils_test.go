package tftp

import (
	"errors"
	"io"
	"net"
	"net/netip"
	"os"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

var sampleRRQ = rrq("/boot/pxelinux.0", "octet", "blksize", "1468", "tsize", "0", "windowsize", "8")

func TestWithDefaults(t *testing.T) {
	c := withDefaults(Config{})
	if c.MaxBlockSize != 1468 || c.MaxWindowSize != 64 || c.Retries != 5 || c.MaxTransfers != 64 ||
		c.MaxPerClient != 8 || c.MaxRequestSize != 512 || c.Timeout != time.Second ||
		c.TransferDeadline != 30*time.Minute || c.MaxWindowBytes != 1<<20 {
		t.Fatalf("defaults %+v", c)
	}
	c = withDefaults(Config{MaxBlockSize: 70000, Timeout: -1, Retries: 2})
	if c.MaxBlockSize != 1468 || c.Timeout != time.Second || c.Retries != 2 {
		t.Fatalf("out of range %+v", c)
	}
	if withDefaults(Config{MaxBlockSize: 65464}).MaxBlockSize != 65464 {
		t.Fatal("65464 is a valid cap")
	}
}

func TestIntOr(t *testing.T) {
	if intOr(5, 1, 10, 7) != 5 || intOr(0, 1, 10, 7) != 7 || intOr(11, 1, 10, 7) != 7 {
		t.Fatal("intOr")
	}
}

func TestLoggerOf(t *testing.T) {
	if loggerOf(nil) == nil {
		t.Fatal("nil logger not replaced")
	}
}

func TestOpcodeOf(t *testing.T) {
	if opcodeOf([]byte{0, 4, 0, 1}) != opACK || opcodeOf([]byte{1}) != 0 || opcodeOf(nil) != 0 {
		t.Fatal("opcodeOf")
	}
}

func TestParseRequestAccepts(t *testing.T) {
	req, err := parseRequest(rrq("a/b", "OcTeT", "BLKSIZE", "1024", "blksize", "8", "tsize"))
	if err != nil {
		t.Fatal(err)
	}
	if req.opcode != opRRQ || req.filename != "a/b" || req.mode != "octet" {
		t.Fatalf("%+v", req)
	}
	if len(req.options) != 1 || req.options[0] != (option{"blksize", "1024"}) {
		t.Fatalf("options %+v; want the first blksize only, the unpaired tsize dropped", req.options)
	}
	if req, _ := parseRequest(requestPacket(opWRQ, "x", "octet")); req.opcode != opWRQ {
		t.Fatal("WRQ")
	}
}

func TestParseRequestRefuses(t *testing.T) {
	malformed := [][]byte{
		{0, 1},
		{0, 1, 'a'},
		{0, 1, 'a', 0, 'o', 'c'},
		rrq("", "octet"),
	}
	for _, p := range malformed {
		if _, err := parseRequest(p); !errors.Is(err, errMalformed) {
			t.Errorf("parseRequest(%q) err=%v; want malformed", p, err)
		}
	}
	for _, p := range [][]byte{nil, {0}, {0, 3, 0, 1}, {0, 4, 0, 0}, {0, 5, 0, 1, 0}, {0, 9, 'a', 0, 'b', 0}} {
		if _, err := parseRequest(p); !errors.Is(err, errIgnore) {
			t.Errorf("parseRequest(%q) err=%v; want ignore", p, err)
		}
	}
}

func TestSplitNulFields(t *testing.T) {
	f := splitNulFields([]byte("a\x00\x00b\x00tail"), 10)
	if len(f) != 3 || f[0] != "a" || f[1] != "" || f[2] != "b" {
		t.Fatalf("%q", f)
	}
	if len(splitNulFields([]byte(strings.Repeat("x\x00", 100)), 5)) != 5 {
		t.Fatal("limit")
	}
	if len(splitNulFields([]byte("no nul"), 5)) != 0 {
		t.Fatal("unterminated")
	}
}

func TestCollectOptions(t *testing.T) {
	o := collectOptions([]string{"TSize", "0", "tsize", "9", "odd"})
	if len(o) != 1 || o[0] != (option{"tsize", "0"}) {
		t.Fatalf("%+v", o)
	}
	if len(collectOptions(nil)) != 0 {
		t.Fatal("empty")
	}
}

func TestParseNumber(t *testing.T) {
	if n, ok := parseNumber("01468"); !ok || n != 1468 {
		t.Fatal("01468")
	}
	for _, s := range []string{"", "-1", "+5", "1e3", "12a", "9999999999", " 1"} {
		if _, ok := parseNumber(s); ok {
			t.Errorf("parseNumber(%q) accepted", s)
		}
	}
}

func TestNegotiate(t *testing.T) {
	cfg := withDefaults(Config{})
	p := negotiate([]option{{"blksize", "65464"}, {"timeout", "3"}, {"tsize", "0"}, {"windowsize", "100"}}, cfg, 42, true)
	if p.blockSize != 1468 || p.timeout != 3*time.Second || p.tsize != 42 || p.window != 64 {
		t.Fatalf("%+v", p)
	}
	if p.accepted != optBlksize|optTimeout|optTsize|optWindow {
		t.Fatalf("accepted %b", p.accepted)
	}
	p = negotiate([]option{{"blksize", "4"}, {"timeout", "0"}, {"timeout", "256"}, {"windowsize", "0"}, {"tsize", "x"}}, cfg, 1, true)
	if p.accepted != 0 || p.blockSize != 512 || p.window != 1 || p.timeout != time.Second {
		t.Fatalf("invalid options taken: %+v", p)
	}
	if p = negotiate([]option{{"tsize", "0"}}, cfg, 9, false); p.accepted != 0 {
		t.Fatal("tsize in netascii")
	}
}

func TestNegotiateFitsWindowToMemory(t *testing.T) {
	cfg := withDefaults(Config{MaxBlockSize: 65464})
	p := negotiate([]option{{"windowsize", "64"}, {"blksize", "65464"}}, cfg, 0, true)
	if p.window != 16 {
		t.Fatalf("window %d; want 16 (1 MiB / 65464)", p.window)
	}
}

func TestApplyOption(t *testing.T) {
	cfg := withDefaults(Config{})
	p := params{blockSize: 512, window: 1}
	applyOption(&p, option{"windowsize", "4"}, cfg, 0, true)
	applyOption(&p, option{"bogus", "4"}, cfg, 0, true)
	if p.window != 4 || p.accepted != optWindow {
		t.Fatalf("%+v", p)
	}
}

func TestClampBlockSize(t *testing.T) {
	if b, ok := clampBlockSize(8, 1468); !ok || b != 8 {
		t.Fatal("8")
	}
	if b, ok := clampBlockSize(99999, 70000); !ok || b != 65464 {
		t.Fatal("above RFC max")
	}
	if _, ok := clampBlockSize(7, 1468); ok {
		t.Fatal("7 accepted")
	}
}

func TestClampWindow(t *testing.T) {
	if w, ok := clampWindow(100, 64); !ok || w != 64 {
		t.Fatal("clamp")
	}
	if _, ok := clampWindow(0, 64); ok {
		t.Fatal("0 accepted")
	}
}

func TestFitWindow(t *testing.T) {
	if fitWindow(64, 512, 1<<20) != 64 || fitWindow(64, 65464, 1<<20) != 16 || fitWindow(4, 65464, 100) != 1 {
		t.Fatal("fitWindow")
	}
}

func TestOackOptions(t *testing.T) {
	p := params{blockSize: 1024, timeout: 2 * time.Second, tsize: 77, window: 3,
		accepted: optBlksize | optTimeout | optTsize | optWindow}
	got := oackOptions(p)
	want := []option{{"blksize", "1024"}, {"timeout", "2"}, {"tsize", "77"}, {"windowsize", "3"}}
	if len(got) != len(want) {
		t.Fatalf("%v", got)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Fatalf("%v", got)
		}
	}
	if len(oackOptions(params{})) != 0 {
		t.Fatal("nothing accepted")
	}
}

func TestParseAck(t *testing.T) {
	if b, ok := parseAck([]byte{0, 4, 0xff, 0xfe}); !ok || b != 65534 {
		t.Fatal("ack")
	}
	for _, p := range [][]byte{{0, 4, 1}, {0, 3, 0, 1}, nil} {
		if _, ok := parseAck(p); ok {
			t.Errorf("parseAck(%v) accepted", p)
		}
	}
}

func TestResolveAck(t *testing.T) {
	cases := []struct {
		acked, sent uint64
		block       uint16
		want        uint64
		ok          bool
	}{
		{0, 1, 1, 1, true},
		{0, 1, 0, 0, true},
		{0, 1, 2, 0, false},
		{65535, 65536, 0, 65536, true},
		{65534, 65538, 1, 65537, true},
		{65536, 65540, 65535, 0, false},
		{131071, 131072, 0, 131072, true},
	}
	for _, c := range cases {
		got, ok := resolveAck(c.acked, c.sent, c.block)
		if got != c.want || ok != c.ok {
			t.Errorf("resolveAck(%d,%d,%d) = %d,%v; want %d,%v", c.acked, c.sent, c.block, got, ok, c.want, c.ok)
		}
	}
}

func TestBackoff(t *testing.T) {
	b := time.Second
	if backoff(b, 0) != b || backoff(b, 1) != 2*b || backoff(b, 3) != 8*b || backoff(b, 30) != 8*b || backoff(b, -1) != b {
		t.Fatal("backoff")
	}
}

func TestAddrPortOf(t *testing.T) {
	ap, ok := addrPortOf(&net.UDPAddr{IP: net.IPv4(10, 0, 0, 1), Port: 69})
	if !ok || ap != netip.MustParseAddrPort("10.0.0.1:69") {
		t.Fatalf("%v %v", ap, ok)
	}
	if _, ok := addrPortOf(&net.TCPAddr{IP: net.IPv4(10, 0, 0, 1)}); ok {
		t.Fatal("TCP accepted")
	}
	if _, ok := addrPortOf((*net.UDPAddr)(nil)); ok {
		t.Fatal("nil accepted")
	}
}

func TestAcceptableSource(t *testing.T) {
	if !acceptableSource(netip.MustParseAddrPort("192.168.1.5:1234")) {
		t.Fatal("ordinary source refused")
	}
	for _, s := range []string{"192.168.1.5:0", "0.0.0.0:1", "255.255.255.255:68", "224.0.0.1:5", "[::]:5", "[ff02::1]:5"} {
		if acceptableSource(netip.MustParseAddrPort(s)) {
			t.Errorf("%s accepted", s)
		}
	}
	if acceptableSource(netip.AddrPort{}) {
		t.Fatal("zero accepted")
	}
}

func TestTreeName(t *testing.T) {
	if n, err := treeName("/boot//pxelinux.cfg/default"); err != nil || n != "boot/pxelinux.cfg/default" {
		t.Fatalf("%q %v", n, err)
	}
	for _, s := range []string{"../x", "a/../../x", "a\\b", ".fssd/stage/x", "a\x01"} {
		if _, err := treeName(s); err != errAccess {
			t.Errorf("treeName(%q) err=%v", s, err)
		}
	}
	if _, err := treeName("/"); err != errNotFound {
		t.Fatal("root")
	}
}

func TestTreeError(t *testing.T) {
	if treeError(fsys.ErrNotFound) != errNotFound || treeError(fsys.ErrIsDir) != errNotFound ||
		treeError(shares.ErrNoShare) != errAccess || treeError(os.ErrPermission) != errServer {
		t.Fatal("treeError")
	}
}

func TestAsProtoError(t *testing.T) {
	if asProtoError(errBusy) != errBusy || asProtoError(io.EOF) != errServer {
		t.Fatal("asProtoError")
	}
}

func TestReadError(t *testing.T) {
	conn, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = conn.Close() }()
	_ = conn.SetReadDeadline(time.Now().Add(time.Millisecond))
	_, _, rerr := conn.ReadFrom(make([]byte, 1))
	if readError(rerr) != errTimeout || readError(io.EOF) != io.EOF {
		t.Fatal("readError")
	}
}

func TestExpandNetascii(t *testing.T) {
	if a, b, two := expandNetascii('\n'); a != '\r' || b != '\n' || !two {
		t.Fatal("LF")
	}
	if a, b, two := expandNetascii('\r'); a != '\r' || b != 0 || !two {
		t.Fatal("CR")
	}
	if a, _, two := expandNetascii('x'); a != 'x' || two {
		t.Fatal("x")
	}
}

func TestNilIfSome(t *testing.T) {
	if nilIfSome(1, io.EOF) != nil || nilIfSome(0, io.EOF) != io.EOF {
		t.Fatal("nilIfSome")
	}
}

func BenchmarkWithDefaults(b *testing.B) {
	for b.Loop() {
		_ = withDefaults(Config{})
	}
}

func BenchmarkIntOr(b *testing.B) {
	for b.Loop() {
		_ = intOr(70000, 8, 65464, 1468)
	}
}

func BenchmarkLoggerOf(b *testing.B) {
	for b.Loop() {
		_ = loggerOf(nil)
	}
}

func BenchmarkOpcodeOf(b *testing.B) {
	for b.Loop() {
		_ = opcodeOf(sampleRRQ)
	}
}

func BenchmarkParseRequest(b *testing.B) {
	for b.Loop() {
		_, _ = parseRequest(sampleRRQ)
	}
}

func BenchmarkSplitNulFields(b *testing.B) {
	for b.Loop() {
		_ = splitNulFields(sampleRRQ[2:], 34)
	}
}

func BenchmarkCollectOptions(b *testing.B) {
	f := []string{"blksize", "1468", "tsize", "0", "windowsize", "8"}
	for b.Loop() {
		_ = collectOptions(f)
	}
}

func BenchmarkParseNumber(b *testing.B) {
	for b.Loop() {
		_, _ = parseNumber("65464")
	}
}

func BenchmarkNegotiate(b *testing.B) {
	cfg := withDefaults(Config{})
	opts := []option{{"blksize", "1468"}, {"tsize", "0"}, {"windowsize", "8"}, {"timeout", "2"}}
	for b.Loop() {
		_ = negotiate(opts, cfg, 1<<25, true)
	}
}

func BenchmarkApplyOption(b *testing.B) {
	cfg := withDefaults(Config{})
	for b.Loop() {
		var p params
		applyOption(&p, option{"blksize", "1468"}, cfg, 0, true)
	}
}

func BenchmarkClampBlockSize(b *testing.B) {
	for b.Loop() {
		_, _ = clampBlockSize(8192, 1468)
	}
}

func BenchmarkClampWindow(b *testing.B) {
	for b.Loop() {
		_, _ = clampWindow(100, 64)
	}
}

func BenchmarkFitWindow(b *testing.B) {
	for b.Loop() {
		_ = fitWindow(64, 65464, 1<<20)
	}
}

func BenchmarkOackOptions(b *testing.B) {
	p := params{blockSize: 1468, tsize: 1 << 25, window: 8, accepted: optBlksize | optTsize | optWindow}
	for b.Loop() {
		_ = oackOptions(p)
	}
}

func BenchmarkParseAck(b *testing.B) {
	pkt := ackPacket(7)
	for b.Loop() {
		_, _ = parseAck(pkt)
	}
}

func BenchmarkResolveAck(b *testing.B) {
	for b.Loop() {
		_, _ = resolveAck(65534, 65538, 1)
	}
}

func BenchmarkBackoff(b *testing.B) {
	for b.Loop() {
		_ = backoff(time.Second, 2)
	}
}

func BenchmarkAddrPortOf(b *testing.B) {
	a := &net.UDPAddr{IP: net.IPv4(10, 0, 0, 1), Port: 69}
	for b.Loop() {
		_, _ = addrPortOf(a)
	}
}

func BenchmarkAcceptableSource(b *testing.B) {
	ap := netip.MustParseAddrPort("192.168.1.5:1234")
	for b.Loop() {
		_ = acceptableSource(ap)
	}
}

func BenchmarkTreeName(b *testing.B) {
	for b.Loop() {
		_, _ = treeName("/boot/pxelinux.cfg/01-aa-bb-cc-dd-ee-ff")
	}
}

func BenchmarkTreeError(b *testing.B) {
	for b.Loop() {
		_ = treeError(shares.ErrNoShare)
	}
}

func BenchmarkAsProtoError(b *testing.B) {
	for b.Loop() {
		_ = asProtoError(errNotFound)
	}
}

func BenchmarkReadError(b *testing.B) {
	for b.Loop() {
		_ = readError(io.EOF)
	}
}

func BenchmarkExpandNetascii(b *testing.B) {
	for b.Loop() {
		_, _, _ = expandNetascii('\n')
	}
}

func BenchmarkNilIfSome(b *testing.B) {
	for b.Loop() {
		_ = nilIfSome(1, io.EOF)
	}
}
