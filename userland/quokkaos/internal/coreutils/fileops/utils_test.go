package fileops

import (
	"errors"
	"io/fs"
	"reflect"
	"testing"
	"time"
)

var testNow = time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC)

func TestJoinPath(t *testing.T) {
	if joinPath("./d", "x") != "./d/x" || joinPath("d/", "x") != "d/x" || joinPath("/", "x") != "/x" {
		t.Fatal("joinPath")
	}
	if joinPath("", "x") == "x" {
		t.Fatal("an empty dir is not the working directory")
	}
}

func TestIsInside(t *testing.T) {
	if !isInside("/a", "/a/b") || !isInside("/a", "/a") || !isInside("/", "/x") {
		t.Fatal("inside")
	}
	if isInside("/a", "/ab") || isInside("/a/b", "/a") {
		t.Fatal("not inside")
	}
}

func TestIsDotOrDotDot(t *testing.T) {
	for _, p := range []string{".", "..", "./", "a/..", "x/./"} {
		if !isDotOrDotDot(p) {
			t.Errorf("%q", p)
		}
	}
	for _, p := range []string{"a", "/", "..a", ".x"} {
		if isDotOrDotDot(p) {
			t.Errorf("%q", p)
		}
	}
}

func TestRelPath(t *testing.T) {
	cases := [][3]string{{"/a/b", "/a/c/f", "../c/f"}, {"/a", "/a/f", "f"}, {"/", "/x", "x"}, {"/a/b", "/a/b", "."}}
	for _, c := range cases {
		if got := relPath(c[0], c[1]); got != c[2] {
			t.Errorf("relPath(%s, %s) = %s", c[0], c[1], got)
		}
	}
	if relPath("/a/b/c", "/") != "../../.." {
		t.Error("up to the root")
	}
}

func TestSplitAbs(t *testing.T) {
	if splitAbs("/") != nil || !reflect.DeepEqual(splitAbs("/a//b/"), []string{"a", "b"}) {
		t.Fatal("splitAbs")
	}
}

func TestFileModeConversions(t *testing.T) {
	for _, m := range []uint32{0, 0o644, 0o4755, 0o2775, 0o1777, 0o7777} {
		if got := fromFileMode(toFileMode(m)); got != m {
			t.Errorf("%o -> %o", m, got)
		}
	}
	if fromFileMode(fs.ModeDir|0o755) != 0o755 {
		t.Error("the type bits leaked into the mode")
	}
}

func TestModeString(t *testing.T) {
	cases := map[uint32]string{0o644: "rw-r--r--", 0o4755: "rwsr-xr-x", 0o4644: "rwSr--r--", 0o2770: "rwxrws---",
		0o1777: "rwxrwxrwt", 0o1776: "rwxrwxrwT", 0: "---------"}
	for m, want := range cases {
		if got := modeString(m); got != want {
			t.Errorf("%o: %s", m, got)
		}
	}
}

func TestParseModeOctal(t *testing.T) {
	m, err := parseMode("4755")
	if err != nil || !m.octal || m.value != 0o4755 {
		t.Fatalf("%+v %v", m, err)
	}
	for _, bad := range []string{"77777", "8", "", "u+q", "u", "a+r,", "g=uo"} {
		if _, err := parseMode(bad); !errors.Is(err, errBadMode) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestApplyModeSymbolic(t *testing.T) {
	cases := []struct {
		mode  string
		start uint32
		isDir bool
		want  uint32
	}{
		{"u+x", 0o644, false, 0o744},
		{"go-r", 0o644, false, 0o600},
		{"a=r", 0o777, false, 0o444},
		{"+x", 0o644, false, 0o755},
		{"+w", 0o444, false, 0o644}, // the umask (022) keeps group and others
		{"=", 0o777, false, 0},
		{"a+X", 0o644, false, 0o644},
		{"a+X", 0o644, true, 0o755},
		{"a+X", 0o744, false, 0o755},
		{"u+s,g+s", 0o755, false, 0o6755},
		{"+t", 0o777, true, 0o1777},
		{"o-t", 0o1777, true, 0o777},
		{"g=u", 0o740, false, 0o770},
		{"o=g", 0o750, false, 0o755},
		{"u-w+x", 0o644, false, 0o544},
		{"u=rwx,go=rx", 0, false, 0o755},
	}
	for _, c := range cases {
		m, err := parseMode(c.mode)
		if err != nil {
			t.Fatalf("%s: %v", c.mode, err)
		}
		if got := applyMode(m, c.start, c.isDir, defaultUmask); got != c.want {
			t.Errorf("%s on %o: %o, want %o", c.mode, c.start, got, c.want)
		}
	}
}

func TestParseDDSize(t *testing.T) {
	cases := map[string]int64{"0": 0, "10": 10, "2c": 2, "3w": 6, "1b": 512, "1K": 1024, "1kB": 1000, "2M": 2 << 20,
		"1MB": 1000000, "1G": 1 << 30, "2x512": 1024, "4KiB": 4096}
	for in, want := range cases {
		if got, err := parseDDSize(in); err != nil || got != want {
			t.Errorf("%s: %d %v", in, got, err)
		}
	}
	for _, bad := range []string{"", "K", "12Q", "-1", "99999999999999999999", "9000000000G", "x"} {
		if _, err := parseDDSize(bad); !errors.Is(err, errBadNumber) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestParseConv(t *testing.T) {
	c, err := parseConv("notrunc,ucase,sync,noerror", ddConv{})
	if err != nil || !c.notrunc || !c.ucase || !c.sync || !c.noerror || c.lcase {
		t.Fatalf("%+v %v", c, err)
	}
	if _, err := parseConv("ucase,lcase", ddConv{}); !errors.Is(err, errCaseConflict) {
		t.Error("ucase with lcase")
	}
	if _, err := parseConv("swab", ddConv{}); !errors.Is(err, errBadConv) {
		t.Error("an unknown conversion")
	}
}

func TestParseStatusLevel(t *testing.T) {
	if s, err := parseStatusLevel("noxfer"); err != nil || s != "noxfer" {
		t.Fatal("noxfer")
	}
	if _, err := parseStatusLevel("loud"); !errors.Is(err, errBadStatus) {
		t.Fatal("loud")
	}
}

func TestParseTouchStamp(t *testing.T) {
	cases := map[string]time.Time{
		"202501021504":  time.Date(2025, 1, 2, 15, 4, 0, 0, time.UTC),
		"2501021504.09": time.Date(2025, 1, 2, 15, 4, 9, 0, time.UTC),
		"7001010000":    time.Date(1970, 1, 1, 0, 0, 0, 0, time.UTC),
		"01021504":      time.Date(2026, 1, 2, 15, 4, 0, 0, time.UTC),
	}
	for in, want := range cases {
		if got, err := parseTouchStamp(in, testNow); err != nil || !got.Equal(want) {
			t.Errorf("%s: %v %v", in, got, err)
		}
	}
	for _, bad := range []string{"", "1234", "202513011200", "202502301200", "01021504.9", "0102150x", "2501021504.99"} {
		if _, err := parseTouchStamp(bad, testNow); !errors.Is(err, errBadDate) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestParseTouchDate(t *testing.T) {
	cases := map[string]time.Time{
		"now":                 testNow,
		"@0":                  time.Unix(0, 0),
		"@1.5":                time.Unix(1, 500000000),
		"2024-02-29":          time.Date(2024, 2, 29, 0, 0, 0, 0, time.UTC),
		"2024-02-29 10:20":    time.Date(2024, 2, 29, 10, 20, 0, 0, time.UTC),
		"2024-02-29 10:20:30": time.Date(2024, 2, 29, 10, 20, 30, 0, time.UTC),
		"2024-02-29T10:20:30": time.Date(2024, 2, 29, 10, 20, 30, 0, time.UTC),
	}
	for in, want := range cases {
		if got, err := parseTouchDate(in, testNow); err != nil || !got.Equal(want) {
			t.Errorf("%s: %v %v", in, got, err)
		}
	}
	for _, bad := range []string{"yesterday", "@x", "@1.x", "2023-02-29", ""} {
		if _, err := parseTouchDate(bad, testNow); !errors.Is(err, errBadDate) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestSplitOwnerSpec(t *testing.T) {
	cases := map[string][3]string{"bob": {"bob", "", "f"}, "bob:users": {"bob", "users", "t"}, ":users": {"", "users", "t"},
		"bob:": {"bob", "", "t"}}
	for in, want := range cases {
		u, g, sep := splitOwnerSpec(in)
		if u != want[0] || g != want[1] || sep != (want[2] == "t") {
			t.Errorf("%s: %s %s %v", in, u, g, sep)
		}
	}
}

func TestParsePreserve(t *testing.T) {
	p, err := parsePreserve("mode,timestamps,links", preserveSet{})
	if err != nil || !p.mode || !p.times || p.owner {
		t.Fatalf("%+v %v", p, err)
	}
	if p, _ := parsePreserve("all", preserveSet{}); !p.owner {
		t.Error("all")
	}
	if _, err := parsePreserve("colour", preserveSet{}); !errors.Is(err, errBadPreserve) {
		t.Error("an unknown attribute")
	}
}

func TestExpandBarePreserve(t *testing.T) {
	got := expandBarePreserve([]string{"--preserve", "a", "--", "--preserve"})
	want := []string{"--preserve=mode,ownership,timestamps", "a", "--", "--preserve"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("%v", got)
	}
	if got := expandBarePreserve([]string{"--preserve=mode"}); got[0] != "--preserve=mode" {
		t.Fatal("a list was changed")
	}
}

func TestTakeDashMode(t *testing.T) {
	mode, rest := takeDashMode([]string{"-R", "-w", "f"})
	if mode != "-w" || !reflect.DeepEqual(rest, []string{"-R", "f"}) {
		t.Fatalf("%s %v", mode, rest)
	}
	if mode, _ := takeDashMode([]string{"-v", "--", "-x"}); mode != "" {
		t.Fatal("a mode after -- or an option was taken")
	}
	if mode, _ := takeDashMode([]string{"-Rv", "u+x"}); mode != "" {
		t.Fatal("an option cluster was taken as a mode")
	}
}

func TestHumanSize(t *testing.T) {
	cases := []struct {
		n, base  float64
		want     string
		prefixed bool
	}{
		{999, 1000, "999 B", false}, {1000, 1000, "1.0 kB", true}, {1023, 1024, "1023 B", false},
		{1048576, 1000, "1.0 MB", true}, {1048576, 1024, "1.0 MiB", true}, {15e6, 1000, "15 MB", true},
		{9.96e3, 1000, "10 kB", true},
	}
	for _, c := range cases {
		if got, p := humanSize(c.n, c.base); got != c.want || p != c.prefixed {
			t.Errorf("%v/%v: %s %v", c.n, c.base, got, p)
		}
	}
}

func TestFormatSeconds(t *testing.T) {
	if formatSeconds(0) != "0" || formatSeconds(0.000123456789) != "0.000123457" || formatSeconds(1.5) != "1.5" {
		t.Fatal(formatSeconds(0.000123456789))
	}
	if formatSeconds(-1) != "-1" {
		t.Fatal("a negative duration")
	}
}

func TestCaseConvert(t *testing.T) {
	b := []byte("Hello, World 1")
	caseConvert(b, true, false)
	if string(b) != "HELLO, WORLD 1" {
		t.Fatal(string(b))
	}
	caseConvert(b, false, true)
	if string(b) != "hello, world 1" {
		t.Fatal(string(b))
	}
	caseConvert(b, false, false)
	if string(b) != "hello, world 1" {
		t.Fatal("no conversion changed the block")
	}
}

func TestAllDigits(t *testing.T) {
	if !allDigits("0123") || allDigits("") || allDigits("12a") {
		t.Fatal("allDigits")
	}
}

func TestStampYear(t *testing.T) {
	if y, _, _ := stampYear("6801010000", 2026); y != 2068 {
		t.Fatal(y)
	}
	if _, _, err := stampYear("123", 2026); !errors.Is(err, errBadDate) {
		t.Fatal("three digits")
	}
}

func TestParseEpoch(t *testing.T) {
	if got, err := parseEpoch("-1"); err != nil || got.Unix() != -1 {
		t.Fatal("a negative epoch")
	}
	if _, err := parseEpoch(""); !errors.Is(err, errBadDate) {
		t.Fatal("empty")
	}
}

func TestPathPrefixes(t *testing.T) {
	if got := pathPrefixes("a/b/c"); !reflect.DeepEqual(got, []string{"a", "a/b", "a/b/c"}) {
		t.Fatal(got)
	}
	if got := pathPrefixes("/x//y/"); !reflect.DeepEqual(got, []string{"/x", "/x//y"}) {
		t.Fatal(got)
	}
	if got := pathPrefixes("/"); got != nil {
		t.Fatal(got)
	}
}

func BenchmarkJoinPath(b *testing.B) {
	for b.Loop() {
		joinPath("/usr/local", "bin")
	}
}

func BenchmarkIsInside(b *testing.B) {
	for b.Loop() {
		isInside("/home/user", "/home/user/src/project")
	}
}

func BenchmarkIsDotOrDotDot(b *testing.B) {
	for b.Loop() {
		isDotOrDotDot("a/b/..")
	}
}

func BenchmarkRelPath(b *testing.B) {
	for b.Loop() {
		relPath("/usr/local/bin", "/usr/lib/x/y")
	}
}

func BenchmarkSplitAbs(b *testing.B) {
	for b.Loop() {
		splitAbs("/usr/local/bin")
	}
}

func BenchmarkFileModeConversions(b *testing.B) {
	for b.Loop() {
		fromFileMode(toFileMode(0o4755))
	}
}

func BenchmarkModeString(b *testing.B) {
	for b.Loop() {
		modeString(0o4755)
	}
}

func BenchmarkParseMode(b *testing.B) {
	for b.Loop() {
		_, _ = parseMode("u=rwx,go=rx,+t")
	}
}

func BenchmarkApplyMode(b *testing.B) {
	m, _ := parseMode("u=rwx,go=rx,g+s,a+X")
	for b.Loop() {
		applyMode(m, 0o644, true, defaultUmask)
	}
}

func BenchmarkParseDDSize(b *testing.B) {
	for b.Loop() {
		_, _ = parseDDSize("2x64K")
	}
}

func BenchmarkParseConv(b *testing.B) {
	for b.Loop() {
		_, _ = parseConv("notrunc,ucase,sync", ddConv{})
	}
}

func BenchmarkParseStatusLevel(b *testing.B) {
	for b.Loop() {
		_, _ = parseStatusLevel("noxfer")
	}
}

func BenchmarkParseTouchStamp(b *testing.B) {
	for b.Loop() {
		_, _ = parseTouchStamp("202501021504.09", testNow)
	}
}

func BenchmarkParseTouchDate(b *testing.B) {
	for b.Loop() {
		_, _ = parseTouchDate("2024-02-29 10:20:30", testNow)
	}
}

func BenchmarkSplitOwnerSpec(b *testing.B) {
	for b.Loop() {
		splitOwnerSpec("bob:users")
	}
}

func BenchmarkParsePreserve(b *testing.B) {
	for b.Loop() {
		_, _ = parsePreserve("mode,ownership,timestamps", preserveSet{})
	}
}

func BenchmarkExpandBarePreserve(b *testing.B) {
	args := []string{"-r", "--preserve", "a", "b"}
	for b.Loop() {
		expandBarePreserve(args)
	}
}

func BenchmarkTakeDashMode(b *testing.B) {
	args := []string{"-R", "-w", "f"}
	for b.Loop() {
		takeDashMode(args)
	}
}

func BenchmarkHumanSize(b *testing.B) {
	for b.Loop() {
		humanSize(123456789, 1024)
	}
}

func BenchmarkFormatSeconds(b *testing.B) {
	for b.Loop() {
		formatSeconds(0.000123456789)
	}
}

func BenchmarkCaseConvert(b *testing.B) {
	block := []byte("The quick brown fox jumps over the lazy dog")
	for b.Loop() {
		caseConvert(block, true, false)
	}
}

func BenchmarkAllDigits(b *testing.B) {
	for b.Loop() {
		allDigits("202501021504")
	}
}

func BenchmarkStampYear(b *testing.B) {
	for b.Loop() {
		_, _, _ = stampYear("2501021504", 2026)
	}
}

func BenchmarkParseEpoch(b *testing.B) {
	for b.Loop() {
		_, _ = parseEpoch("1700000000.25")
	}
}

func BenchmarkPathPrefixes(b *testing.B) {
	for b.Loop() {
		pathPrefixes("/usr/local/share/doc")
	}
}

func TestBaseName(t *testing.T) {
	cases := map[string]string{"a/b/": "b", "/": "/", "//": "/", "x": "x", "": "."}
	for in, want := range cases {
		if got := baseName(in); got != want {
			t.Errorf("%q: %q", in, got)
		}
	}
}

func BenchmarkBaseName(b *testing.B) {
	for b.Loop() {
		baseName("/usr/local/bin/")
	}
}

func TestSetSpecial(t *testing.T) {
	b := []byte("rwx--x--x")
	setSpecial(b, 2, true, 's')
	setSpecial(b, 5, true, 's')
	setSpecial(b, 8, false, 't')
	if string(b) != "rws--s--x" {
		t.Fatal(string(b))
	}
	b = []byte("rw-------")
	setSpecial(b, 2, true, 's')
	if string(b) != "rwS------" {
		t.Fatal(string(b))
	}
}

func TestParseClause(t *testing.T) {
	c, err := parseClause("go-w+x")
	if err != nil || c.who != classG|classO || len(c.actions) != 2 || c.actions[1].bits != 0o111 {
		t.Fatalf("%+v %v", c, err)
	}
	for _, bad := range []string{"", "go", "u+z", "u=gq"} {
		if _, err := parseClause(bad); !errors.Is(err, errBadMode) {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestWhoMask(t *testing.T) {
	if whoMask('u') != classU || whoMask('g') != classG || whoMask('o') != classO || whoMask('a') != allModes {
		t.Fatal("whoMask")
	}
	if whoMask('z') != allModes {
		t.Fatal("an unknown letter is not narrower than a")
	}
}

func TestParseAction(t *testing.T) {
	a, next, err := parseAction("u=g,o", 1)
	if err != nil || a.op != '=' || a.copyFrom != 'g' || next != 3 {
		t.Fatalf("%+v %d %v", a, next, err)
	}
	if _, _, err := parseAction("ur", 1); !errors.Is(err, errBadMode) {
		t.Fatal("a letter where an operator belongs")
	}
}

func TestPermLetter(t *testing.T) {
	if bits, cond, ok := permLetter('X'); !ok || !cond || bits != 0 {
		t.Fatal("X")
	}
	if bits, _, ok := permLetter('s'); !ok || bits != 0o6000 {
		t.Fatal("s")
	}
	if _, _, ok := permLetter('q'); ok {
		t.Fatal("q")
	}
}

func TestApplyAction(t *testing.T) {
	if applyAction(classU, modeAction{op: '+', bits: 0o111}, 0o644, false, defaultUmask) != 0o744 {
		t.Fatal("u+x")
	}
	if applyAction(0, modeAction{op: '-', bits: 0o222}, 0o666, false, defaultUmask) != 0o466 {
		t.Fatal("-w under the umask")
	}
	if applyAction(classO, modeAction{op: '='}, 0o777, false, 0) != 0o770 {
		t.Fatal("o=")
	}
}

func TestActionBits(t *testing.T) {
	if actionBits(modeAction{copyFrom: 'u'}, 0o750, false) != 0o777 {
		t.Fatal("copy u")
	}
	if actionBits(modeAction{condX: true}, 0o644, false) != 0 || actionBits(modeAction{condX: true}, 0o644, true) != 0o111 {
		t.Fatal("X")
	}
}

func TestParseDDFactor(t *testing.T) {
	if n, err := parseDDFactor("3K"); err != nil || n != 3072 {
		t.Fatal("3K")
	}
	if _, err := parseDDFactor("3Q"); !errors.Is(err, errBadNumber) {
		t.Fatal("3Q")
	}
}

func TestScaledNumber(t *testing.T) {
	if scaledNumber(1.04) != "1.0" || scaledNumber(9.99) != "10" || scaledNumber(123.4) != "123" {
		t.Fatal(scaledNumber(9.99))
	}
	if scaledNumber(0) != "0.0" {
		t.Fatal("zero")
	}
}

func BenchmarkSetSpecial(b *testing.B) {
	buf := []byte("rwxr-xr-x")
	for b.Loop() {
		setSpecial(buf, 2, true, 's')
	}
}

func BenchmarkParseClause(b *testing.B) {
	for b.Loop() {
		_, _ = parseClause("go-w+x")
	}
}

func BenchmarkWhoMask(b *testing.B) {
	for b.Loop() {
		whoMask('g')
	}
}

func BenchmarkParseAction(b *testing.B) {
	for b.Loop() {
		_, _, _ = parseAction("u+rwx", 1)
	}
}

func BenchmarkPermLetter(b *testing.B) {
	for b.Loop() {
		permLetter('w')
	}
}

func BenchmarkApplyAction(b *testing.B) {
	a := modeAction{op: '+', bits: 0o111}
	for b.Loop() {
		applyAction(classU, a, 0o644, false, defaultUmask)
	}
}

func BenchmarkActionBits(b *testing.B) {
	a := modeAction{condX: true, bits: 0o444}
	for b.Loop() {
		actionBits(a, 0o644, true)
	}
}

func BenchmarkParseDDFactor(b *testing.B) {
	for b.Loop() {
		_, _ = parseDDFactor("64K")
	}
}

func BenchmarkScaledNumber(b *testing.B) {
	for b.Loop() {
		scaledNumber(9.96)
	}
}

func BenchmarkToFileMode(b *testing.B) {
	for b.Loop() {
		toFileMode(0o4755)
	}
}

func BenchmarkFromFileMode(b *testing.B) {
	m := toFileMode(0o2775)
	for b.Loop() {
		fromFileMode(m)
	}
}
