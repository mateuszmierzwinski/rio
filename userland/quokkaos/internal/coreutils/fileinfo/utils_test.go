package fileinfo

import (
	"bytes"
	"errors"
	"io/fs"
	"reflect"
	"strings"
	"syscall"
	"testing"
	"time"
)

var (
	benchTime  = time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC)
	benchLens  = []int{4, 4, 3, 5, 3, 12, 7, 9, 1, 2, 18, 6}
	benchMount = []mountEntry{{"/dev/a", "/", "xfs"}, {"/dev/b", "/boot", "vfat"}, {"proc", "/proc", "proc"}}
)

func TestTypeOf(t *testing.T) {
	if ft, ok := typeOf(fs.ModeDir | 0o755); !ok || ft.letter != 'd' {
		t.Error("dir")
	}
	if ft, ok := typeOf(fs.ModeDevice | fs.ModeCharDevice); !ok || ft.letter != 'c' {
		t.Error("char device")
	}
	if _, ok := typeOf(0o644); ok {
		t.Error("regular file has a type")
	}
}

func TestModeString(t *testing.T) {
	cases := map[fs.FileMode]string{
		0o644: "-rw-r--r--", fs.ModeDir | 0o755: "drwxr-xr-x", fs.ModeSymlink | 0o777: "lrwxrwxrwx",
		fs.ModeSetuid | 0o755: "-rwsr-xr-x", fs.ModeSetuid | 0o644: "-rwSr--r--", fs.ModeSetgid | 0o2750: "-rwxr-s---",
		fs.ModeDir | fs.ModeSticky | 0o777: "drwxrwxrwt", fs.ModeDir | fs.ModeSticky | 0o776: "drwxrwxrwT",
		fs.ModeNamedPipe | 0o600: "prw-------", fs.ModeDevice | 0o660: "brw-rw----", 0: "----------",
	}
	for m, want := range cases {
		if got := modeString(m); got != want {
			t.Errorf("%v: %s, want %s", m, got, want)
		}
	}
}

func TestFoldSpecial(t *testing.T) {
	b := []byte("-rwxr--r--")
	foldSpecial(b, 3, true, 's')
	foldSpecial(b, 6, true, 's')
	foldSpecial(b, 9, false, 't')
	if string(b) != "-rwsr-Sr--" {
		t.Errorf("%s", b)
	}
}

func TestPermBitsAndUnixMode(t *testing.T) {
	if permBits(fs.ModeSetuid|fs.ModeSticky|0o755) != 0o5755 || permBits(0o644) != 0o644 {
		t.Error("permBits")
	}
	if unixMode(0o644) != 0o100644 || unixMode(fs.ModeDir|0o755) != 0o40755 || unixMode(fs.ModeSymlink|0o777) != 0o120777 {
		t.Error("unixMode")
	}
	if permBits(0) != 0 || unixMode(0) != unixRegular {
		t.Error("zero mode")
	}
}

func TestFileTypeName(t *testing.T) {
	if fileTypeName(0o644, 3) != "regular file" || fileTypeName(0o644, 0) != "regular empty file" ||
		fileTypeName(fs.ModeSocket, 0) != "socket" || fileTypeName(fs.ModeDir, 40) != "directory" {
		t.Error("fileTypeName")
	}
}

func TestIndicatorOfAndClassifyMark(t *testing.T) {
	cases := []struct {
		m     fs.FileMode
		style int
		want  string
	}{
		{fs.ModeDir, indicatorClassify, "/"}, {fs.ModeDir, indicatorSlash, "/"}, {fs.ModeDir, indicatorNone, ""},
		{fs.ModeSymlink, indicatorClassify, "@"}, {fs.ModeSymlink, indicatorSlash, ""},
		{fs.ModeNamedPipe, indicatorClassify, "|"}, {fs.ModeSocket, indicatorClassify, "="},
		{0o755, indicatorClassify, "*"}, {0o644, indicatorClassify, ""},
	}
	for _, c := range cases {
		if got := indicatorOf(c.m, c.style); got != c.want {
			t.Errorf("%v %d: %q", c.m, c.style, got)
		}
	}
	if classifyMark(fs.ModeDevice) != "" {
		t.Error("device marked")
	}
}

func TestCeilDiv(t *testing.T) {
	if ceilDiv(1025, 1024) != 2 || ceilDiv(1024, 1024) != 1 || ceilDiv(0, 7) != 0 {
		t.Error("ceilDiv")
	}
	if ceilDiv(5, 0) != 0 {
		t.Error("zero divisor")
	}
}

func TestHumanSize(t *testing.T) {
	cases := map[uint64]string{
		0: "0", 512: "512", 1023: "1023", 1024: "1.0K", 1025: "1.1K", 10239: "10K", 10240: "10K", 10241: "11K",
		1048575: "1.0M", 1572864: "1.5M", 1 << 30: "1.0G", 1<<64 - 1: "16E",
	}
	for n, want := range cases {
		if got := humanSize(n, 1024); got != want {
			t.Errorf("%d: %s, want %s", n, got, want)
		}
	}
	if humanSize(1500, 1000) != "1.5k" || humanSize(999, 1000) != "999" || humanSize(1999999, 1000) != "2.0M" {
		t.Error("si")
	}
	if humanSize(5, 1) != "5" || humanSize(5, 0) != "5" {
		t.Error("bad base")
	}
}

func TestScaledSize(t *testing.T) {
	if scaledSize(9*1024+1023, 1024, 1024, "KMG", 0) != "10K" || scaledSize(2048, 1024, 1024, "KMG", 0) != "2.0K" {
		t.Error("scaledSize")
	}
	if scaledSize(1023*1024+1, 1024, 1024, "KMG", 0) != "1.0M" {
		t.Error("carry to next unit")
	}
}

func TestDisplayName(t *testing.T) {
	name := "a\nb\x1b[31m c\\\xff"
	if displayName(name, quoteLiteral) != name {
		t.Error("literal")
	}
	if got := displayName(name, quoteHide); got != "a?b?[31m c\\?" {
		t.Errorf("hide: %q", got)
	}
	if got := displayName(name, quoteEscape); got != `a\nb\033[31m\ c\\\377` {
		t.Errorf("escape: %q", got)
	}
	if displayName("plain", quoteHide) != "plain" || displayName("", quoteEscape) != "" {
		t.Error("plain")
	}
}

func TestUnsafeRuneEscapeRuneOctalBytes(t *testing.T) {
	if !unsafeRune("\x07", 0, '\a') || unsafeRune("é", 0, 'é') || !unsafeRune("\xfe", 0, 0xfffd) {
		t.Error("unsafeRune")
	}
	if unsafeRune("�", 0, 0xfffd) {
		t.Error("a real U+FFFD is not unsafe")
	}
	if escapeRune("\t", 0, '\t') != `\t` || escapeRune("\x01", 0, 1) != `\001` || escapeRune(" ", 0, ' ') != `\ ` {
		t.Error("escapeRune")
	}
	if octalBytes("\x00\xff") != `\000\377` || octalBytes("") != "" {
		t.Error("octalBytes")
	}
}

func TestBaseName(t *testing.T) {
	cases := [][3]string{{"/usr/lib", "", "lib"}, {"/usr/lib///", "", "lib"}, {"/", "", "/"}, {"//", "", "/"},
		{"", "", ""}, {"a.c", ".c", "a"}, {".c", ".c", ".c"}, {"a.c", ".h", "a.c"}, {"x", "", "x"}}
	for _, c := range cases {
		if got := baseName(c[0], c[1]); got != c[2] {
			t.Errorf("%q %q: %q", c[0], c[1], got)
		}
	}
}

func TestDirName(t *testing.T) {
	cases := map[string]string{"/usr/lib": "/usr", "/usr/": "/", "usr": ".", "/": "/", "": ".", "a//b//": "a", "//a": "/"}
	for in, want := range cases {
		if got := dirName(in); got != want {
			t.Errorf("%q: %q", in, got)
		}
	}
}

func TestJoinPathAndSplitComponents(t *testing.T) {
	if joinPath("/", "a") != "/a" || joinPath("d", "a") != "d/a" || joinPath("d/", "a") != "d/a" {
		t.Error("joinPath")
	}
	if !reflect.DeepEqual(splitComponents("//a/./b/../"), []string{"a", ".", "b", ".."}) || splitComponents("/") != nil {
		t.Error("splitComponents")
	}
}

func TestRelativePath(t *testing.T) {
	cases := [][3]string{{"/a/b", "/a/b/c", "c"}, {"/a/b", "/a", ".."}, {"/a/b", "/a/b", "."},
		{"/a/b", "/x/y", "../../x/y"}, {"/", "/a", "a"}, {"/a", "/", ".."}}
	for _, c := range cases {
		if got := relativePath(c[0], c[1]); got != c[2] {
			t.Errorf("%v: %q", c, got)
		}
	}
}

func TestParseTemplate(t *testing.T) {
	tpl, err := parseTemplate("/tmp/aXXXXb.txt", "", false)
	if err != nil || tpl != (mktempTemplate{prefix: "/tmp/a", xs: 4, suffix: "b.txt"}) {
		t.Errorf("%+v %v", tpl, err)
	}
	tpl, err = parseTemplate("XXX", ".c", true)
	if err != nil || tpl != (mktempTemplate{prefix: "", xs: 3, suffix: ".c"}) {
		t.Errorf("%+v %v", tpl, err)
	}
	bad := map[string]error{"aXX": errTooFewX, "abc": errTooFewX, "aXXX/b": errSuffixSlash}
	for in, want := range bad {
		if _, err := parseTemplate(in, "", false); !errors.Is(err, want) {
			t.Errorf("%q: %v", in, err)
		}
	}
	if _, err := parseTemplate("aXXXb", ".c", true); !errors.Is(err, errSuffixNoX) {
		t.Error(err)
	}
	if _, err := parseTemplate("aXXX", "/c", true); !errors.Is(err, errSuffixSlash) {
		t.Error(err)
	}
}

func TestRandomCharsAndAppendUnbiased(t *testing.T) {
	s, err := randomChars(bytes.NewReader([]byte{0, 1, 61, 62, 255, 247, 0, 0, 0, 0, 0, 0, 0}), 5)
	if err != nil || s != "AB9A9" {
		t.Errorf("%q %v", s, err)
	}
	if _, err := randomChars(bytes.NewReader(nil), 3); err == nil {
		t.Error("empty source accepted")
	}
	if _, err := randomChars(bytes.NewReader(bytes.Repeat([]byte{250}, 1<<12)), 3); !errors.Is(err, errBadRandom) {
		t.Errorf("biased source: %v", err)
	}
	if got := appendUnbiased(nil, []byte{248, 255, 1}, 2); string(got) != "B" {
		t.Errorf("%q", got)
	}
}

func TestVersionOrder(t *testing.T) {
	ordered := []string{"a", "a1", "a2", "a10", "a10b", "b", "file-1.9", "file-1.10"}
	for i := 0; i+1 < len(ordered); i++ {
		if !versionLess(ordered[i], ordered[i+1]) || versionLess(ordered[i+1], ordered[i]) {
			t.Errorf("%s < %s", ordered[i], ordered[i+1])
		}
	}
	if versionLess("x", "x") || versionCompare("a01", "a1") != 0 || !versionLess("a01", "a1") {
		t.Error("equal versions")
	}
	if run, rest := leadingRun("12ab"); run != "12" || rest != "ab" {
		t.Error("leadingRun")
	}
	if !isDigit('7') || isDigit('a') || compareRun("010", "9") <= 0 || compareRun("a", "b") >= 0 {
		t.Error("compareRun")
	}
}

func TestExtensionOf(t *testing.T) {
	if extensionOf("a.tar.gz") != ".gz" || extensionOf("noext") != "" || extensionOf(".bashrc") != ".bashrc" {
		t.Error("extensionOf")
	}
}

func TestIsRecent(t *testing.T) {
	if !isRecent(benchTime.Add(-time.Hour), benchTime) || !isRecent(benchTime, benchTime) {
		t.Error("recent")
	}
	if isRecent(benchTime.AddDate(0, -7, 0), benchTime) || isRecent(benchTime.Add(time.Minute), benchTime) {
		t.Error("old or future counted recent")
	}
}

func TestFormatStrftime(t *testing.T) {
	tm := time.Date(2026, 3, 5, 7, 8, 9, 12, time.UTC)
	cases := map[string]string{"%b %e %H:%M": "Mar  5 07:08", "%Y-%m-%d %T.%N %z": "2026-03-05 07:08:09.000000012 +0000",
		"1%%2": "1%2", "%s": "1772694489", "%Q": "%Q", "end%": "end%", "plain 2006": "plain 2006"}
	for f, want := range cases {
		if got := formatStrftime(tm, f); got != want {
			t.Errorf("%q: %q, want %q", f, got, want)
		}
	}
	if strftimeDirective(tm, 'j') != "064" || strftimeDirective(tm, 'q') != "%q" {
		t.Error("strftimeDirective")
	}
}

func TestParseTimeStyle(t *testing.T) {
	if st, err := parseTimeStyle("+%Y\n%H"); err != nil || st.old != "%Y" || st.recent != "%H" {
		t.Errorf("%+v", st)
	}
	if st, err := parseTimeStyle("+%F"); err != nil || st.old != "%F" || st.recent != "%F" {
		t.Errorf("%+v", st)
	}
	if st, _ := parseTimeStyle("posix-long-iso"); st != namedTimeStyles["locale"] {
		t.Error("posix-")
	}
	if _, err := parseTimeStyle("bogus"); !errors.Is(err, errInvalidArgument) {
		t.Error("bogus accepted")
	}
}

func TestParseWidth(t *testing.T) {
	if parseWidth("120") != 120 || parseWidth("0") != 0 || parseWidth("-3") != 0 || parseWidth("x") != 0 {
		t.Error("parseWidth")
	}
}

func TestLayoutGridAndColumnWidths(t *testing.T) {
	got := layoutGrid([]int{4, 4, 3, 5, 3}, 20, false)
	if got.cols != 3 || !reflect.DeepEqual(got.widths, []int{6, 7, 3}) {
		t.Errorf("%+v", got)
	}
	if got := layoutGrid([]int{30, 30}, 20, false); got.cols != 1 {
		t.Errorf("too wide: %+v", got)
	}
	if got := layoutGrid(nil, 80, true); got.cols != 1 {
		t.Errorf("empty: %+v", got)
	}
	if !reflect.DeepEqual(columnWidths([]int{1, 1, 1}, 2, true), []int{3, 3}) {
		t.Error("columnWidths")
	}
	if sumInts([]int{1, 2, 3}) != 6 || sumInts(nil) != 0 {
		t.Error("sumInts")
	}
}

func TestIndentText(t *testing.T) {
	if indentText(4, 6) != "  " || indentText(4, 16) != "\t\t" || indentText(5, 9) != "\t " || indentText(9, 9) != "" {
		t.Errorf("%q %q %q", indentText(4, 6), indentText(4, 16), indentText(5, 9))
	}
}

func TestPercentUsed(t *testing.T) {
	if percentUsed(47, 53) != "47%" || percentUsed(1, 999) != "1%" || percentUsed(0, 0) != "-" || percentUsed(5, 0) != "100%" {
		t.Error("percentUsed")
	}
}

func TestMounts(t *testing.T) {
	ms := parseMounts("/dev/a / xfs rw 0 0\n\nbad line\n/dev/b /mnt\\040disk vfat rw 0 0\n")
	if len(ms) != 2 || ms[1].target != "/mnt disk" || ms[1].fstype != "vfat" {
		t.Fatalf("%+v", ms)
	}
	if decodeMountField(`a\134b\09`) != `a\b\09` || decodeMountField(`x\`) != `x\` {
		t.Error("decodeMountField")
	}
	if !isOctal("017") || isOctal("018") || isOctal("") {
		t.Error("isOctal")
	}
	if !isPseudoFS("proc") || !isPseudoFS("synthfs") || isPseudoFS("xfs") || isPseudoFS("vfat") {
		t.Error("isPseudoFS")
	}
}

func TestMountOfAndIsUnder(t *testing.T) {
	if m, ok := mountOf(benchMount, "/boot/efi"); !ok || m.source != "/dev/b" {
		t.Errorf("%+v", m)
	}
	if m, _ := mountOf(benchMount, "/bootx"); m.source != "/dev/a" {
		t.Errorf("%+v", m)
	}
	if _, ok := mountOf(nil, "/x"); ok {
		t.Error("no mounts")
	}
	if !isUnder("/a/b", "/a") || isUnder("/ab", "/a") || !isUnder("/x", "/") {
		t.Error("isUnder")
	}
}

func TestDeviceNumbers(t *testing.T) {
	dev := uint64(259<<8 | 3)
	if devMajor(dev) != 259 || devMinor(dev) != 3 || devMajor(0) != 0 || devMinor(0) != 0 {
		t.Error("devMajor/devMinor")
	}
	big := uint64(0x12000)<<32 | uint64(0x345)<<8 | uint64(0x600)<<12 | 0x78 // makedev(0x12345, 0x678)
	if devMajor(big) != 0x12345 || devMinor(big) != 0x678 {
		t.Errorf("%x %x", devMajor(big), devMinor(big))
	}
}

func TestExpandEscapes(t *testing.T) {
	cases := map[string]string{`a\tb\n`: "a\tb\n", `\101\x42`: "AB", `\q`: `\q`, `end\`: `end\`, `\xZ`: `\xZ`, `\\`: `\`}
	for in, want := range cases {
		if got := expandEscapes(in); got != want {
			t.Errorf("%q: %q", in, got)
		}
	}
	if s, n := escapeAt("0777"); s != "\x3f" || n != 3 {
		t.Errorf("%q %d", s, n)
	}
	if numericPrefix("19z", 3, 10) != 2 || numericPrefix("z", 3, 10) != 0 || numericPrefix("ff", 2, 16) != 2 {
		t.Error("numericPrefix")
	}
}

func TestParseDirectiveAndReadNumber(t *testing.T) {
	spec, conv, next := parseDirective("%-10.3sX", 1)
	if spec != (fieldSpec{left: true, width: 10, prec: 3}) || conv != "s" || next != 7 {
		t.Errorf("%+v %q %d", spec, conv, next)
	}
	if _, conv, _ := parseDirective("%Hd", 1); conv != "Hd" {
		t.Error(conv)
	}
	if _, conv, next := parseDirective("%05", 1); conv != "" || next != 3 {
		t.Error("unterminated")
	}
	if n, i := readNumber("12x", 0); n != 12 || i != 2 {
		t.Error("readNumber")
	}
	if n, _ := readNumber(strings.Repeat("9", 40), 0); n <= 0 {
		t.Error("readNumber overflowed")
	}
}

func TestPadField(t *testing.T) {
	num, txt := statValue{text: "42", numeric: true}, statValue{text: "hello"}
	cases := []struct {
		v    statValue
		spec fieldSpec
		want string
	}{
		{num, fieldSpec{width: 5, prec: -1}, "   42"}, {num, fieldSpec{width: 5, zero: true, prec: -1}, "00042"},
		{num, fieldSpec{width: 5, left: true, prec: -1}, "42   "}, {txt, fieldSpec{width: 7, zero: true, prec: -1}, "  hello"},
		{txt, fieldSpec{prec: 2}, "he"}, {statValue{text: "-7", numeric: true}, fieldSpec{width: 4, zero: true, prec: -1}, "-007"},
		{txt, fieldSpec{width: 2, prec: -1}, "hello"},
	}
	for _, c := range cases {
		if got := padField(c.v, c.spec); got != c.want {
			t.Errorf("%+v %+v: %q", c.v, c.spec, got)
		}
	}
}

func TestIsMissing(t *testing.T) {
	if !isMissing(&fs.PathError{Err: syscall.ENOENT}) || !isMissing(syscall.ENOTDIR) || isMissing(syscall.EACCES) || isMissing(nil) {
		t.Error("isMissing")
	}
}

func BenchmarkTypeOf(b *testing.B) {
	for b.Loop() {
		typeOf(fs.ModeDevice | fs.ModeCharDevice)
	}
}

func BenchmarkModeString(b *testing.B) {
	for b.Loop() {
		modeString(fs.ModeDir | fs.ModeSticky | 0o777)
	}
}

func BenchmarkFoldSpecial(b *testing.B) {
	buf := []byte("-rwxr-xr-x")
	for b.Loop() {
		foldSpecial(buf, 3, true, 's')
	}
}

func BenchmarkPermBits(b *testing.B) {
	for b.Loop() {
		permBits(fs.ModeSetuid | 0o755)
	}
}

func BenchmarkUnixMode(b *testing.B) {
	for b.Loop() {
		unixMode(fs.ModeDir | 0o755)
	}
}

func BenchmarkFileTypeName(b *testing.B) {
	for b.Loop() {
		fileTypeName(0o644, 0)
	}
}

func BenchmarkIndicatorOf(b *testing.B) {
	for b.Loop() {
		indicatorOf(0o755, indicatorClassify)
	}
}

func BenchmarkClassifyMark(b *testing.B) {
	for b.Loop() {
		classifyMark(fs.ModeSocket)
	}
}

func BenchmarkCeilDiv(b *testing.B) {
	for b.Loop() {
		ceilDiv(123456789, 1024)
	}
}

func BenchmarkHumanSize(b *testing.B) {
	for b.Loop() {
		humanSize(123456789, 1024)
	}
}

func BenchmarkScaledSize(b *testing.B) {
	for b.Loop() {
		scaledSize(1572864, 1<<20, 1024, "KMG", 1)
	}
}

func BenchmarkDisplayName(b *testing.B) {
	for b.Loop() {
		displayName("a\nb\x1b[31m c", quoteEscape)
	}
}

func BenchmarkUnsafeRune(b *testing.B) {
	for b.Loop() {
		unsafeRune("\xff", 0, 0xfffd)
	}
}

func BenchmarkEscapeRune(b *testing.B) {
	for b.Loop() {
		escapeRune("\x1b", 0, 0x1b)
	}
}

func BenchmarkOctalBytes(b *testing.B) {
	for b.Loop() {
		octalBytes("\x00\xff\x1b")
	}
}

func BenchmarkBaseName(b *testing.B) {
	for b.Loop() {
		baseName("/usr/lib/libc.so///", ".so")
	}
}

func BenchmarkDirName(b *testing.B) {
	for b.Loop() {
		dirName("/usr/lib/libc.so///")
	}
}

func BenchmarkJoinPath(b *testing.B) {
	for b.Loop() {
		joinPath("/usr/lib", "libc.so")
	}
}

func BenchmarkSplitComponents(b *testing.B) {
	for b.Loop() {
		splitComponents("/usr/./lib/../share/doc/")
	}
}

func BenchmarkRelativePath(b *testing.B) {
	for b.Loop() {
		relativePath("/usr/lib/x", "/usr/share/doc")
	}
}

func BenchmarkParseTemplate(b *testing.B) {
	for b.Loop() {
		_, _ = parseTemplate("/tmp/tmp.XXXXXXXXXX", "", false)
	}
}

func BenchmarkRandomChars(b *testing.B) {
	src := bytes.Repeat([]byte{1, 2, 3, 250}, 1<<10)
	for b.Loop() {
		_, _ = randomChars(bytes.NewReader(src), 10)
	}
}

func BenchmarkAppendUnbiased(b *testing.B) {
	buf := []byte{1, 2, 250, 3, 4, 5, 6, 7, 8, 9, 10, 11}
	for b.Loop() {
		appendUnbiased(make([]byte, 0, 10), buf, 10)
	}
}

func BenchmarkVersionLess(b *testing.B) {
	for b.Loop() {
		versionLess("file-1.10.2", "file-1.9.12")
	}
}

func BenchmarkVersionCompare(b *testing.B) {
	for b.Loop() {
		versionCompare("a10b2", "a10b10")
	}
}

func BenchmarkLeadingRun(b *testing.B) {
	for b.Loop() {
		leadingRun("12345abc")
	}
}

func BenchmarkIsDigit(b *testing.B) {
	for b.Loop() {
		isDigit('5')
	}
}

func BenchmarkCompareRun(b *testing.B) {
	for b.Loop() {
		compareRun("000123", "122")
	}
}

func BenchmarkExtensionOf(b *testing.B) {
	for b.Loop() {
		extensionOf("archive.tar.gz")
	}
}

func BenchmarkIsRecent(b *testing.B) {
	for b.Loop() {
		isRecent(benchTime.Add(-time.Hour), benchTime)
	}
}

func BenchmarkFormatStrftime(b *testing.B) {
	for b.Loop() {
		formatStrftime(benchTime, "%Y-%m-%d %H:%M:%S.%N %z")
	}
}

func BenchmarkStrftimeDirective(b *testing.B) {
	for b.Loop() {
		strftimeDirective(benchTime, 'b')
	}
}

func BenchmarkParseTimeStyle(b *testing.B) {
	for b.Loop() {
		_, _ = parseTimeStyle("+%Y\n%H:%M")
	}
}

func BenchmarkParseWidth(b *testing.B) {
	for b.Loop() {
		parseWidth("132")
	}
}

func BenchmarkLayoutGrid(b *testing.B) {
	for b.Loop() {
		layoutGrid(benchLens, 80, false)
	}
}

func BenchmarkColumnWidths(b *testing.B) {
	for b.Loop() {
		columnWidths(benchLens, 4, true)
	}
}

func BenchmarkSumInts(b *testing.B) {
	for b.Loop() {
		sumInts(benchLens)
	}
}

func BenchmarkIndentText(b *testing.B) {
	for b.Loop() {
		indentText(5, 31)
	}
}

func BenchmarkPercentUsed(b *testing.B) {
	for b.Loop() {
		percentUsed(185367164, 212897156)
	}
}

func BenchmarkIsPseudoFS(b *testing.B) {
	for b.Loop() {
		isPseudoFS("cgroup2")
	}
}

func BenchmarkDecodeMountField(b *testing.B) {
	for b.Loop() {
		decodeMountField(`/mnt/my\040disk\011x`)
	}
}

func BenchmarkIsOctal(b *testing.B) {
	for b.Loop() {
		isOctal("0755")
	}
}

func BenchmarkParseMounts(b *testing.B) {
	data := strings.Repeat("/dev/a / xfs rw 0 0\nproc /proc proc rw 0 0\n", 20)
	for b.Loop() {
		parseMounts(data)
	}
}

func BenchmarkMountOf(b *testing.B) {
	for b.Loop() {
		mountOf(benchMount, "/boot/efi/x")
	}
}

func BenchmarkIsUnder(b *testing.B) {
	for b.Loop() {
		isUnder("/boot/efi", "/boot")
	}
}

func BenchmarkDevMajor(b *testing.B) {
	for b.Loop() {
		devMajor(259<<8 | 3)
	}
}

func BenchmarkDevMinor(b *testing.B) {
	for b.Loop() {
		devMinor(259<<8 | 3)
	}
}

func BenchmarkExpandEscapes(b *testing.B) {
	for b.Loop() {
		expandEscapes(`%n\t%s\n\101\x42`)
	}
}

func BenchmarkEscapeAt(b *testing.B) {
	for b.Loop() {
		escapeAt("x41")
	}
}

func BenchmarkNumericPrefix(b *testing.B) {
	for b.Loop() {
		numericPrefix("777", 3, 8)
	}
}

func BenchmarkParseDirective(b *testing.B) {
	for b.Loop() {
		parseDirective("%-10.3s", 1)
	}
}

func BenchmarkReadNumber(b *testing.B) {
	for b.Loop() {
		readNumber("12345x", 0)
	}
}

func BenchmarkPadField(b *testing.B) {
	v := statValue{text: "42", numeric: true}
	for b.Loop() {
		padField(v, fieldSpec{width: 8, zero: true, prec: -1})
	}
}

func BenchmarkIsMissing(b *testing.B) {
	err := &fs.PathError{Err: syscall.ENOENT}
	for b.Loop() {
		isMissing(err)
	}
}
