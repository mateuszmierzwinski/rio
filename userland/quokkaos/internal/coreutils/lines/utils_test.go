package lines

import (
	"errors"
	"math"
	"reflect"
	"strings"
	"testing"
)

func TestObsoleteCount(t *testing.T) {
	if !isObsoleteCount("-5") || !isObsoleteCount("-120") {
		t.Error("-NUM is the old form")
	}
	if isObsoleteCount("-") || isObsoleteCount("-n") || isObsoleteCount("-5c") || isObsoleteCount("5") {
		t.Error("only -NUM is the old form")
	}
	if got := rewriteObsoleteCount([]string{"-5", "f"}, "n"); !reflect.DeepEqual(got, []string{"-n", "5", "f"}) {
		t.Errorf("%q", got)
	}
	if got := rewriteObsoleteCount([]string{"f", "-5"}, "n"); !reflect.DeepEqual(got, []string{"f", "-5"}) {
		t.Errorf("only the first argument: %q", got)
	}
	if rewriteObsoleteCount(nil, "n") != nil {
		t.Error("no arguments")
	}
}

func TestParseCount(t *testing.T) {
	for s, n := range map[string]int64{"0": 0, "10": 10, "2b": 1024, "1K": 1024, "1kB": 1000, "3MiB": 3 << 20,
		"99999999999999999999": math.MaxInt64, "9999999999T": math.MaxInt64} {
		if got, err := parseCount(s); got != n || err != nil {
			t.Errorf("%s: %d %v", s, got, err)
		}
	}
	for _, s := range []string{"", "x", "1x", "K", "-1", "1.5"} {
		if _, err := parseCount(s); !errors.Is(err, ErrInvalidCount) {
			t.Errorf("%q accepted", s)
		}
	}
}

func TestParseSignedCount(t *testing.T) {
	if c, err := parseSignedCount("+5"); c != (signedCount{n: 5, sign: '+'}) || err != nil {
		t.Errorf("%+v %v", c, err)
	}
	if c, err := parseSignedCount("-2K"); c != (signedCount{n: 2048, sign: '-'}) || err != nil {
		t.Errorf("%+v %v", c, err)
	}
	if _, err := parseSignedCount("+"); err == nil {
		t.Error("a sign alone is no count")
	}
	if _, err := parseSignedCount("--1"); err == nil {
		t.Error("two signs")
	}
}

func TestAppendVisible(t *testing.T) {
	src := []byte("a\tb\x01\x7f\x80\x89\xff")
	if got := string(appendVisible(nil, src, true, true)); got != "a^Ib^A^?M-^@M-^IM-^?" {
		t.Errorf("all: %q", got)
	}
	if got := string(appendVisible(nil, src, false, false)); got != string(src) {
		t.Errorf("none: %q", got)
	}
	if got := string(appendVisible([]byte(">"), []byte("\t\x01"), false, true)); got != ">\t^A" {
		t.Errorf("-v keeps tabs: %q", got)
	}
}

func TestAppendVisibleByteAndControl(t *testing.T) {
	if string(appendVisibleByte(nil, '\t', true, false)) != "^I" || string(appendVisibleByte(nil, 0x9b, false, true)) != "M-^[" {
		t.Error("appendVisibleByte")
	}
	if string(appendVisibleByte(nil, 0x9b, false, false)) != "\x9b" {
		t.Error("without -v a byte is itself")
	}
	if string(appendControl(nil, 0)) != "^@" || string(appendControl(nil, 'x')) != "x" || string(appendControl(nil, 0x7f)) != "^?" {
		t.Error("appendControl")
	}
}

func TestSplitRecords(t *testing.T) {
	join := func(r [][]byte) string { return string(bytesJoin(r, "|")) }
	if got := join(splitRecords([]byte("a\nb\nc"), []byte("\n"), false)); got != "a\n|b\n|c" {
		t.Errorf("after: %q", got)
	}
	if got := join(splitRecords([]byte("a\nb\n"), []byte("\n"), true)); got != "a|\nb|\n" {
		t.Errorf("before: %q", got)
	}
	if got := join(splitRecords([]byte("x::y"), []byte("::"), false)); got != "x::|y" {
		t.Errorf("long separator: %q", got)
	}
	if splitRecords(nil, []byte("\n"), false) != nil || join(splitRecords([]byte("none"), []byte(","), false)) != "none" {
		t.Error("no separator")
	}
}

// bytesJoin joins records with sep, for the record tests.
func bytesJoin(r [][]byte, sep string) []byte {
	parts := make([]string, len(r))
	for i, p := range r {
		parts[i] = string(p)
	}
	return []byte(strings.Join(parts, sep))
}

func TestReverseRunes(t *testing.T) {
	if reverseRunes("abc") != "cba" || reverseRunes("żółw") != "włóż" || reverseRunes("") != "" {
		t.Error("reverseRunes")
	}
	if reverseRunes("a\xff\xc5") != "\xc5\xffa" {
		t.Error("bytes that are not UTF-8 move whole")
	}
}

func TestFoldColumnAndLineColumn(t *testing.T) {
	if foldColumn(3, '\t', false) != 8 || foldColumn(8, '\t', false) != 16 || foldColumn(5, 'x', false) != 6 {
		t.Error("advance")
	}
	if foldColumn(0, '\b', false) != 0 || foldColumn(4, '\b', false) != 3 || foldColumn(9, '\r', false) != 0 {
		t.Error("back")
	}
	if foldColumn(3, '\t', true) != 4 || foldColumn(3, '\b', true) != 4 {
		t.Error("bytes count one each")
	}
	if lineColumn([]byte("ab\tż"), false) != 9 || lineColumn([]byte("ab\tż"), true) != 5 || lineColumn(nil, false) != 0 {
		t.Error("lineColumn")
	}
}

func TestIsBlank(t *testing.T) {
	if !isBlank(' ') || !isBlank('\t') || isBlank('\n') || isBlank('x') {
		t.Error("isBlank")
	}
}

func TestParseTabStops(t *testing.T) {
	if ts, err := parseTabStops("4"); ts.every != 4 || err != nil {
		t.Errorf("%+v %v", ts, err)
	}
	if ts, err := parseTabStops("2, 5 9"); !reflect.DeepEqual(ts.list, []int{2, 5, 9}) || err != nil {
		t.Errorf("%+v %v", ts, err)
	}
	for _, s := range []string{"", "0", "-1", "3,3", "5,2", "a", "1,,x"} {
		if _, err := parseTabStops(s); !errors.Is(err, ErrInvalidTabStops) {
			t.Errorf("%q accepted", s)
		}
	}
}

func TestTabStopsNext(t *testing.T) {
	every := tabStops{every: 4}
	if n, ok := every.next(0); n != 4 || !ok {
		t.Error("every")
	}
	if n, _ := every.next(4); n != 8 {
		t.Error("from a stop to the next")
	}
	list := tabStops{list: []int{2, 5}}
	if n, ok := list.next(2); n != 5 || !ok {
		t.Error("list")
	}
	if _, ok := list.next(5); ok {
		t.Error("past the last stop")
	}
}

func TestDigits(t *testing.T) {
	if digits(0) != 1 || digits(9) != 1 || digits(10) != 2 || digits(math.MaxInt64) != 19 {
		t.Error("digits")
	}
}

func TestAddInt64(t *testing.T) {
	if s, ok := addInt64(2, -5); s != -3 || !ok {
		t.Error("in range")
	}
	if _, ok := addInt64(math.MaxInt64, 1); ok {
		t.Error("overflow up")
	}
	if _, ok := addInt64(math.MinInt64, -1); ok {
		t.Error("overflow down")
	}
}

func TestSplitSeqArgs(t *testing.T) {
	opts, nums := splitSeqArgs([]string{"-w", "-5", "-s", "-1", "x", "--", "-f"})
	if !reflect.DeepEqual(opts, []string{"-w", "-s", "-1", "x"}) || !reflect.DeepEqual(nums, []string{"-5", "-f"}) {
		t.Errorf("%q %q", opts, nums)
	}
	opts, nums = splitSeqArgs([]string{"-f"})
	if !reflect.DeepEqual(opts, []string{"-f"}) || nums != nil {
		t.Errorf("a value flag with nothing after: %q %q", opts, nums)
	}
}

func TestIsNumberArg(t *testing.T) {
	for _, s := range []string{"1", "-2.5", "+3", "1e3", "inf", "-Infinity", "1e999"} {
		if !isNumberArg(s) {
			t.Errorf("%s", s)
		}
	}
	for _, s := range []string{"", "-w", "1x", "--", "1,5"} {
		if isNumberArg(s) {
			t.Errorf("%q", s)
		}
	}
}

func TestFracDigits(t *testing.T) {
	if fracDigits("1") != 0 || fracDigits("1.250") != 3 || fracDigits("-.5") != 1 {
		t.Error("decimals")
	}
	if fracDigits("1e3") != -1 || fracDigits("inf") != -1 || fracDigits("0x1p3") != -1 {
		t.Error("no fixed precision")
	}
}

func TestTranslateSeqFormat(t *testing.T) {
	for in, out := range map[string]string{"%g": "%.6g", "%.3G": "%.3G", "x%-+08.2f%%": "x%-+08.2f%%", "%'f": "%f", "%%%e": "%%%e"} {
		if got, err := translateSeqFormat(in); got != out || err != nil {
			t.Errorf("%s: %s %v", in, got, err)
		}
	}
	for in, want := range map[string]error{"x": ErrNoDirective, "%%": ErrNoDirective, "%f%g": ErrManyDirectives,
		"%d": ErrUnknownDirective, "%": ErrUnknownDirective, "%5": ErrUnknownDirective, "%s": ErrUnknownDirective} {
		if _, err := translateSeqFormat(in); !errors.Is(err, want) {
			t.Errorf("%q: %v", in, err)
		}
	}
}

func TestFindDirectiveAndDirectiveEnd(t *testing.T) {
	if s, e, err := findDirective("ab%-5.2fcd"); s != 2 || e != 8 || err != nil {
		t.Errorf("%d %d %v", s, e, err)
	}
	if _, _, err := findDirective("100%%"); !errors.Is(err, ErrNoDirective) {
		t.Error("only %%")
	}
	if directiveEnd("%08.3e!", 1) != 6 || directiveEnd("%0", 1) != 2 {
		t.Error("directiveEnd")
	}
}

func TestTranslateDirective(t *testing.T) {
	if d, err := translateDirective("%G"); d != "%.6G" || err != nil {
		t.Errorf("%s %v", d, err)
	}
	if _, err := translateDirective("%x"); !errors.Is(err, ErrUnknownDirective) {
		t.Errorf("%%x: %v", err)
	}
}

func BenchmarkIsObsoleteCount(b *testing.B) {
	for b.Loop() {
		isObsoleteCount("-120")
	}
}

func BenchmarkRewriteObsoleteCount(b *testing.B) {
	args := []string{"-5", "file"}
	for b.Loop() {
		rewriteObsoleteCount(args, "n")
	}
}

func BenchmarkParseCount(b *testing.B) {
	for b.Loop() {
		_, _ = parseCount("64KiB")
	}
}

func BenchmarkParseSignedCount(b *testing.B) {
	for b.Loop() {
		_, _ = parseSignedCount("+100")
	}
}

func BenchmarkAppendVisible(b *testing.B) {
	src := []byte(strings.Repeat("text\t\x01\xff", 64))
	buf := make([]byte, 0, 1024)
	for b.Loop() {
		buf = appendVisible(buf[:0], src, true, true)
	}
}

func BenchmarkAppendVisibleByte(b *testing.B) {
	for b.Loop() {
		appendVisibleByte(nil, 0x9b, true, true)
	}
}

func BenchmarkAppendControl(b *testing.B) {
	for b.Loop() {
		appendControl(nil, 0x01)
	}
}

func BenchmarkSplitRecords(b *testing.B) {
	data := []byte(strings.Repeat("a line of text\n", 1000))
	for b.Loop() {
		splitRecords(data, []byte("\n"), false)
	}
}

func BenchmarkReverseRunes(b *testing.B) {
	for b.Loop() {
		reverseRunes("zażółć gęślą jaźń")
	}
}

func BenchmarkFoldColumn(b *testing.B) {
	for b.Loop() {
		foldColumn(13, '\t', false)
	}
}

func BenchmarkLineColumn(b *testing.B) {
	line := []byte("some\ttext with żółć")
	for b.Loop() {
		lineColumn(line, false)
	}
}

func BenchmarkIsBlank(b *testing.B) {
	for b.Loop() {
		isBlank('\t')
	}
}

func BenchmarkParseTabStops(b *testing.B) {
	for b.Loop() {
		_, _ = parseTabStops("4,8,12,20")
	}
}

func BenchmarkTabStopsNext(b *testing.B) {
	ts := tabStops{list: []int{4, 8, 12, 20, 40}}
	for b.Loop() {
		ts.next(13)
	}
}

func BenchmarkDigits(b *testing.B) {
	for b.Loop() {
		digits(123456789)
	}
}

func BenchmarkAddInt64(b *testing.B) {
	for b.Loop() {
		addInt64(math.MaxInt64-5, 3)
	}
}

func BenchmarkSplitSeqArgs(b *testing.B) {
	args := []string{"-w", "-s", ",", "-5", "1", "10"}
	for b.Loop() {
		splitSeqArgs(args)
	}
}

func BenchmarkIsNumberArg(b *testing.B) {
	for b.Loop() {
		isNumberArg("-12.5")
	}
}

func BenchmarkFracDigits(b *testing.B) {
	for b.Loop() {
		fracDigits("12.125")
	}
}

func BenchmarkTranslateSeqFormat(b *testing.B) {
	for b.Loop() {
		_, _ = translateSeqFormat("value: %08.3g%%")
	}
}

func BenchmarkFindDirective(b *testing.B) {
	for b.Loop() {
		_, _, _ = findDirective("value: %08.3g%%")
	}
}

func BenchmarkDirectiveEnd(b *testing.B) {
	for b.Loop() {
		directiveEnd("%-+08.3g", 1)
	}
}

func BenchmarkTranslateDirective(b *testing.B) {
	for b.Loop() {
		_, _ = translateDirective("%'08g")
	}
}
