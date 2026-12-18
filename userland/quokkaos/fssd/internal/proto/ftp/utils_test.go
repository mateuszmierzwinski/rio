package ftp

import (
	"context"
	"errors"
	"net"
	"os"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

func TestWithDefaults(t *testing.T) {
	got := withDefaults(Config{PassiveMin: 60000, PassiveMax: 50000})
	if got.MaxConns != defaultMaxConns || got.MaxConnsPerIP != defaultMaxConnsPerIP ||
		got.IdleTimeout != defaultIdleTimeout || got.LoginTimeout != defaultLoginTimeout ||
		got.DataTimeout != defaultDataTimeout || got.MaxLoginFailures != defaultMaxLoginFailures ||
		got.FailDelay != defaultFailDelay {
		t.Errorf("defaults not applied: %+v", got)
	}
	if got.PassiveMin != 0 || got.PassiveMax != 0 {
		t.Error("an inverted passive range was kept")
	}
	kept := withDefaults(Config{MaxConns: 3, PassiveMin: 50000, PassiveMax: 50099, IdleTimeout: time.Second})
	if kept.MaxConns != 3 || kept.PassiveMin != 50000 || kept.IdleTimeout != time.Second {
		t.Errorf("explicit values overwritten: %+v", kept)
	}
}

func TestPositiveOrTakesTheDefaultForZeroAndBelow(t *testing.T) {
	if positiveOr(0, 5) != 5 || positiveOr(-1, 5) != 5 || positiveOr(2, 5) != 2 {
		t.Error("positiveOr, int")
	}
	if positiveOr(0, time.Second) != time.Second || positiveOr(time.Millisecond, time.Second) != time.Millisecond {
		t.Error("positiveOr, duration")
	}
}

func TestValidPassiveRange(t *testing.T) {
	if !validPassiveRange(50000, 50099) || !validPassiveRange(1, 1) {
		t.Error("valid range refused")
	}
	if validPassiveRange(0, 10) || validPassiveRange(10, 9) || validPassiveRange(65000, 70000) {
		t.Error("invalid range accepted")
	}
}

func TestPublicIPv4(t *testing.T) {
	if !publicIPv4("192.168.1.2").Equal(net.IPv4(192, 168, 1, 2)) {
		t.Error("IPv4 literal refused")
	}
	for _, bad := range []string{"", "nas.local", "::1", "1.2.3"} {
		if publicIPv4(bad) != nil {
			t.Errorf("publicIPv4(%q) accepted", bad)
		}
	}
}

func TestStripTelnet(t *testing.T) {
	cases := map[string]string{
		"ABOR":                      "ABOR",
		"\xff\xf4\xff\xf2ABOR":      "ABOR",
		"\xff\xf4\xffABOR":          "ABOR", // DM lost as urgent data
		"\xff\xfb\x01NOOP":          "NOOP",
		"STOR a\xff\xffb":           "STOR a\xffb",
		"X\xff":                     "X\xff",
		"\xff\xfd\x18\xff\xfe\x01Q": "Q",
	}
	for in, want := range cases {
		if got := string(stripTelnet([]byte(in))); got != want {
			t.Errorf("stripTelnet(%q) = %q; want %q", in, got, want)
		}
	}
}

func TestParseCommand(t *testing.T) {
	v, a, err := parseCommand([]byte("stor my file.txt\r"))
	if err != nil || v != "STOR" || a != "my file.txt" {
		t.Errorf("parseCommand = %q %q %v", v, a, err)
	}
	if v, a, err := parseCommand([]byte("PWD")); err != nil || v != "PWD" || a != "" {
		t.Errorf("no-arg = %q %q %v", v, a, err)
	}
	for _, bad := range []string{"", "AB", "TOOLONG x", "R3TR x", "RETR a\rDELE b", "RETR a\x00b", "RETR a\nb"} {
		if _, _, err := parseCommand([]byte(bad)); !errors.Is(err, errSyntax) {
			t.Errorf("parseCommand(%q) accepted", bad)
		}
	}
}

func TestValidVerb(t *testing.T) {
	if !validVerb("MKD") || !validVerb("mlsd") || validVerb("MK") || validVerb("ABCDE") || validVerb("A-CD") {
		t.Error("validVerb")
	}
}

func TestResolveVirtual(t *testing.T) {
	cases := []struct{ cwd, arg, want string }{
		{"/", "pub", "/pub"},
		{"/pub", "a/b", "/pub/a/b"},
		{"/pub/a", "..", "/pub"},
		{"/pub", "..", "/"},
		{"/", "..", "/"},
		{"/", "../../../etc/passwd", "/etc/passwd"},
		{"/pub/x", "/docs/./y//z", "/docs/y/z"},
		{"/pub", "", "/pub"},
		{"/pub", "a\\..\\b", "/pub/a\\..\\b"},
	}
	for _, c := range cases {
		if got := resolveVirtual(c.cwd, c.arg); got != c.want {
			t.Errorf("resolveVirtual(%q, %q) = %q; want %q", c.cwd, c.arg, got, c.want)
		}
	}
}

func TestSplitVirtual(t *testing.T) {
	if got := splitVirtual("/"); got.share != "" || got.name != "" {
		t.Errorf("/ = %+v", got)
	}
	if got := splitVirtual("/pub"); got.share != "pub" || got.name != "" {
		t.Errorf("/pub = %+v", got)
	}
	if got := splitVirtual("/pub/a/b"); got.share != "pub" || got.name != "a/b" || got.path != "/pub/a/b" {
		t.Errorf("/pub/a/b = %+v", got)
	}
}

func TestStripListOptions(t *testing.T) {
	cases := map[string]string{"": "", "-la": "", "-a /pub": "/pub", "-l -a x y": "x y", "dir": "dir", "./-x": "./-x"}
	for in, want := range cases {
		if got := stripListOptions(in); got != want {
			t.Errorf("stripListOptions(%q) = %q; want %q", in, got, want)
		}
	}
}

func TestSanitizeAndHasControl(t *testing.T) {
	if sanitizeText("plain ż") != "plain ż" || hasControl("plain") {
		t.Error("clean text changed")
	}
	if got := sanitizeText("a\r\n200 x\x7f"); got != "a??200 x?" || !hasControl("a\tb") {
		t.Errorf("sanitizeText = %q", got)
	}
}

func TestQuotePath(t *testing.T) {
	if got := quotePath(`/pub/say "hi"`); got != `"/pub/say ""hi"""` {
		t.Errorf("quotePath = %s", got)
	}
	if got := quotePath("/a\r\n257 \"x"); got != `"/a??257 ""x"` {
		t.Errorf("quotePath control = %s", got)
	}
}

func TestIsAnonymous(t *testing.T) {
	if !isAnonymous("Anonymous") || !isAnonymous("ftp") || isAnonymous("alice") {
		t.Error("isAnonymous")
	}
}

func TestParseRest(t *testing.T) {
	if n, err := parseRest("1048576"); err != nil || n != 1048576 {
		t.Error("parseRest valid")
	}
	for _, bad := range []string{"-5", "x", "", "99999999999999999999", "1 2"} {
		if _, err := parseRest(bad); err == nil {
			t.Errorf("parseRest(%q) accepted", bad)
		}
	}
}

func TestParsePORT(t *testing.T) {
	a, err := parsePORT("192,168,1,5,195,80")
	if err != nil || !a.IP.Equal(net.IPv4(192, 168, 1, 5)) || a.Port != 50000 {
		t.Errorf("parsePORT = %v, %v", a, err)
	}
	for _, bad := range []string{"1,2,3,4,5", "1,2,3,4,5,256", "a,b,c,d,e,f", "", "1,2,3,4,5,6,7", "-1,2,3,4,5,6"} {
		if _, err := parsePORT(bad); err == nil {
			t.Errorf("parsePORT(%q) accepted", bad)
		}
	}
}

func TestParseEPRT(t *testing.T) {
	a, err := parseEPRT("|1|10.0.0.1|6446|")
	if err != nil || !a.IP.Equal(net.IPv4(10, 0, 0, 1)) || a.Port != 6446 {
		t.Errorf("parseEPRT v4 = %v, %v", a, err)
	}
	if a, err := parseEPRT("!2!::1!7000!"); err != nil || a.Port != 7000 {
		t.Errorf("parseEPRT v6 = %v, %v", a, err)
	}
	for _, bad := range []string{"", "|", "|1|10.0.0.1|6446", "|2|10.0.0.1|6446|", "|1|::1|1|", "|3|1.2.3.4|1|", "|1|x|1|", "|1|1.2.3.4|70000|"} {
		if _, err := parseEPRT(bad); err == nil {
			t.Errorf("parseEPRT(%q) accepted", bad)
		}
	}
}

func TestFamilyMismatch(t *testing.T) {
	v4, v6 := net.IPv4(1, 2, 3, 4), net.ParseIP("::1")
	if familyMismatch("1", v4) || familyMismatch("2", v6) || !familyMismatch("2", v4) || !familyMismatch("9", v4) {
		t.Error("familyMismatch")
	}
}

func TestCheckActiveTarget(t *testing.T) {
	peer := net.IPv4(10, 0, 0, 5)
	if checkActiveTarget(&net.TCPAddr{IP: net.IPv4(10, 0, 0, 5), Port: 40000}, peer) != nil {
		t.Error("the client's own address refused")
	}
	for _, bad := range []*net.TCPAddr{{IP: net.IPv4(10, 0, 0, 6), Port: 40000}, {IP: peer, Port: 25}, {IP: peer, Port: 0}} {
		if !errors.Is(checkActiveTarget(bad, peer), errBounce) {
			t.Errorf("bounce target %v accepted", bad)
		}
	}
}

func TestAddressFamily(t *testing.T) {
	if addressFamily(net.IPv4(1, 2, 3, 4)) != 1 || addressFamily(net.ParseIP("fe80::1")) != 2 {
		t.Error("addressFamily")
	}
}

func TestRemoteIPAndKey(t *testing.T) {
	ip := remoteIP(&net.TCPAddr{IP: net.ParseIP("::ffff:10.1.2.3"), Port: 1})
	if ipKey(ip) != "10.1.2.3" || ipKey(net.ParseIP("::1")) != "::1" {
		t.Errorf("ipKey = %q", ipKey(ip))
	}
	if remoteIP(&net.UDPAddr{}) != nil {
		t.Error("remoteIP of UDP")
	}
}

func TestNextBackoff(t *testing.T) {
	if nextBackoff(0) != minBackoff || nextBackoff(minBackoff) != 2*minBackoff || nextBackoff(maxBackoff) != maxBackoff {
		t.Error("nextBackoff")
	}
}

func TestSleepCtx(t *testing.T) {
	if !sleepCtx(context.Background(), time.Millisecond) {
		t.Error("full sleep reported cut short")
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if sleepCtx(ctx, time.Hour) {
		t.Error("cancelled sleep reported complete")
	}
}

func TestRandomOffset(t *testing.T) {
	if randomOffset(1) != 0 || randomOffset(0) != 0 {
		t.Error("degenerate range")
	}
	seen := map[int]bool{}
	for range 200 {
		n := randomOffset(10)
		if n < 0 || n >= 10 {
			t.Fatalf("randomOffset(10) = %d", n)
		}
		seen[n] = true
	}
	if len(seen) < 5 {
		t.Errorf("randomOffset hardly varies: %v", seen)
	}
}

func TestEarliest(t *testing.T) {
	a, b := time.Unix(1, 0), time.Unix(2, 0)
	if !earliest(a, b).Equal(a) || !earliest(b, a).Equal(a) {
		t.Error("earliest")
	}
}

func TestWrapLocal(t *testing.T) {
	if wrapLocal(nil) != nil {
		t.Error("wrapLocal(nil)")
	}
	err := wrapLocal(fsys.ErrNoSpace)
	if !errors.Is(err, errLocal) || !errors.Is(err, fsys.ErrNoSpace) {
		t.Error("wrapLocal lost an error")
	}
}

func TestReplyForError(t *testing.T) {
	cases := []struct {
		err  error
		code int
	}{
		{fsys.ErrNotFound, 550}, {shares.ErrNoShare, 550}, {fsys.ErrReadOnly, 550},
		{fsys.ErrInvalidName, 553}, {wrapLocal(fsys.ErrNoSpace), 552}, {errBadOffset, 554},
		{errDataOpen, 425}, {errAcrossShares, 553},
	}
	for _, c := range cases {
		if code, _ := replyForError(c.err); code != c.code {
			t.Errorf("replyForError(%v) = %d; want %d", c.err, code, c.code)
		}
	}
	code, text := replyForError(&os.PathError{Op: "open", Path: "/srv/secret", Err: os.ErrPermission})
	if code != 451 || text != msgLocalError {
		t.Errorf("unknown error = %d %q", code, text)
	}
}

func TestIsTimeout(t *testing.T) {
	if !isTimeout(os.ErrDeadlineExceeded) || isTimeout(errors.New("x")) || isTimeout(nil) {
		t.Error("isTimeout")
	}
}

func TestRunsDuringTransfer(t *testing.T) {
	if !runsDuringTransfer("ABOR") || !runsDuringTransfer("STAT") || runsDuringTransfer("RETR") {
		t.Error("runsDuringTransfer")
	}
}

func BenchmarkWithDefaults(b *testing.B) {
	for b.Loop() {
		_ = withDefaults(Config{PassiveMin: 50000, PassiveMax: 50099})
	}
}

func BenchmarkPositiveOrInt(b *testing.B) {
	for b.Loop() {
		_ = positiveOr(0, 8)
	}
}

func BenchmarkPositiveOrDuration(b *testing.B) {
	for b.Loop() {
		_ = positiveOr(0, time.Second)
	}
}

func BenchmarkValidPassiveRange(b *testing.B) {
	for b.Loop() {
		_ = validPassiveRange(50000, 50099)
	}
}

func BenchmarkPublicIPv4(b *testing.B) {
	for b.Loop() {
		_ = publicIPv4("192.168.86.95")
	}
}

func BenchmarkStripTelnet(b *testing.B) {
	in := []byte("\xff\xf4\xff\xf2ABOR")
	buf := make([]byte, len(in))
	for b.Loop() {
		copy(buf, in)
		_ = stripTelnet(buf)
	}
}

func BenchmarkParseCommand(b *testing.B) {
	in := []byte("STOR photos/2026/IMG_0001.jpg\r")
	buf := make([]byte, len(in))
	for b.Loop() {
		copy(buf, in)
		_, _, _ = parseCommand(buf)
	}
}

func BenchmarkValidVerb(b *testing.B) {
	for b.Loop() {
		_ = validVerb("MLSD")
	}
}

func BenchmarkResolveVirtual(b *testing.B) {
	for b.Loop() {
		_ = resolveVirtual("/pub/photos/2026", "../2025/./holiday/IMG_0001.jpg")
	}
}

func BenchmarkSplitVirtual(b *testing.B) {
	for b.Loop() {
		_ = splitVirtual("/pub/photos/2026/IMG_0001.jpg")
	}
}

func BenchmarkStripListOptions(b *testing.B) {
	for b.Loop() {
		_ = stripListOptions("-la /pub/photos")
	}
}

func BenchmarkSanitizeText(b *testing.B) {
	for b.Loop() {
		_ = sanitizeText("photos/2026/IMG\r\n_0001.jpg")
	}
}

func BenchmarkHasControl(b *testing.B) {
	for b.Loop() {
		_ = hasControl("photos/2026/IMG_0001.jpg")
	}
}

func BenchmarkQuotePath(b *testing.B) {
	for b.Loop() {
		_ = quotePath(`/pub/say "hi"`)
	}
}

func BenchmarkIsAnonymous(b *testing.B) {
	for b.Loop() {
		_ = isAnonymous("alice")
	}
}

func BenchmarkParseRest(b *testing.B) {
	for b.Loop() {
		_, _ = parseRest("1073741824")
	}
}

func BenchmarkParsePORT(b *testing.B) {
	for b.Loop() {
		_, _ = parsePORT("192,168,1,5,195,80")
	}
}

func BenchmarkParseEPRT(b *testing.B) {
	for b.Loop() {
		_, _ = parseEPRT("|1|192.168.1.5|50000|")
	}
}

func BenchmarkFamilyMismatch(b *testing.B) {
	ip := net.IPv4(1, 2, 3, 4)
	for b.Loop() {
		_ = familyMismatch("1", ip)
	}
}

func BenchmarkCheckActiveTarget(b *testing.B) {
	peer := net.IPv4(10, 0, 0, 5)
	addr := &net.TCPAddr{IP: peer, Port: 40000}
	for b.Loop() {
		_ = checkActiveTarget(addr, peer)
	}
}

func BenchmarkAddressFamily(b *testing.B) {
	ip := net.IPv4(1, 2, 3, 4)
	for b.Loop() {
		_ = addressFamily(ip)
	}
}

func BenchmarkRemoteIP(b *testing.B) {
	addr := &net.TCPAddr{IP: net.IPv4(1, 2, 3, 4), Port: 21}
	for b.Loop() {
		_ = remoteIP(addr)
	}
}

func BenchmarkIPKey(b *testing.B) {
	ip := net.ParseIP("::ffff:10.1.2.3")
	for b.Loop() {
		_ = ipKey(ip)
	}
}

func BenchmarkNextBackoff(b *testing.B) {
	for b.Loop() {
		_ = nextBackoff(40 * time.Millisecond)
	}
}

func BenchmarkSleepCtx(b *testing.B) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	for b.Loop() {
		_ = sleepCtx(ctx, time.Hour)
	}
}

func BenchmarkRandomOffset(b *testing.B) {
	for b.Loop() {
		_ = randomOffset(100)
	}
}

func BenchmarkEarliest(b *testing.B) {
	x, y := time.Unix(1, 0), time.Unix(2, 0)
	for b.Loop() {
		_ = earliest(x, y)
	}
}

func BenchmarkWrapLocal(b *testing.B) {
	for b.Loop() {
		_ = wrapLocal(fsys.ErrNoSpace)
	}
}

func BenchmarkReplyForError(b *testing.B) {
	for b.Loop() {
		_, _ = replyForError(errDataOpen)
	}
}

func BenchmarkIsTimeout(b *testing.B) {
	for b.Loop() {
		_ = isTimeout(os.ErrDeadlineExceeded)
	}
}

func BenchmarkRunsDuringTransfer(b *testing.B) {
	for b.Loop() {
		_ = runsDuringTransfer("RETR")
	}
}

func TestKeepsRest(t *testing.T) {
	if !keepsRest("REST") || !keepsRest("EPSV") || !keepsRest("TYPE") || keepsRest("DELE") || keepsRest("RETR") {
		t.Error("keepsRest")
	}
}

func BenchmarkKeepsRest(b *testing.B) {
	for b.Loop() {
		_ = keepsRest("EPSV")
	}
}
