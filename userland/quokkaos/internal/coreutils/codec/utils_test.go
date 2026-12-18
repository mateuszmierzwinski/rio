package codec

import (
	"reflect"
	"testing"
)

func TestEscapeName(t *testing.T) {
	if s, esc := escapeName("plain.txt"); s != "plain.txt" || esc {
		t.Errorf("plain: %q %v", s, esc)
	}
	if s, esc := escapeName("a\\b\nc\rd"); s != `a\\b\nc\rd` || !esc {
		t.Errorf("escaped: %q %v", s, esc)
	}
}

func TestUnescapeName(t *testing.T) {
	if s, err := unescapeName(`a\\b\nc\rd`); s != "a\\b\nc\rd" || err != nil {
		t.Errorf("good: %q %v", s, err)
	}
	for _, bad := range []string{`a\`, `a\x`, `\t`} {
		if _, err := unescapeName(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestIsHex(t *testing.T) {
	if !isHex("09afAF", 6) {
		t.Error("hex refused")
	}
	if isHex("09ag", 4) || isHex("09a", 4) || isHex("", 1) {
		t.Error("non-hex accepted")
	}
}

func TestParseCheckLine(t *testing.T) {
	want := checkEntry{digest: helloMD5, name: "f"}
	for _, line := range []string{helloMD5 + "  f", helloMD5 + " *f", helloMD5 + " f", "MD5 (f) = " + helloMD5,
		"  " + helloMD5 + "  f\r"} {
		if e, ok := parseCheckLine(line, "MD5", 32); !ok || e != want {
			t.Errorf("%q: %+v %v", line, e, ok)
		}
	}
	if e, ok := parseCheckLine(`\`+helloMD5+`  a\nb`, "MD5", 32); !ok || e.name != "a\nb" {
		t.Errorf("escaped: %+v %v", e, ok)
	}
	for _, bad := range []string{"", "garbage", helloMD5, helloMD5 + "  ", helloMD5[:31] + "  f", "SHA1 (f) = " + helloMD5,
		"MD5 (f) " + helloMD5, `\` + helloMD5 + `  a\q`, "z" + helloMD5[1:] + "  f"} {
		if _, ok := parseCheckLine(bad, "MD5", 32); ok {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestSplitLines(t *testing.T) {
	if e, ok := splitBSDLine("MD5 (a) = b) = c", "MD5"); !ok || e.name != "a) = b" || e.digest != "c" {
		t.Errorf("bsd: %+v", e)
	}
	if _, ok := splitBSDLine("MD5 a = b", "MD5"); ok {
		t.Error("bsd without parentheses")
	}
	if e, ok := splitGNULine("ab *n", 2); !ok || e.name != "n" {
		t.Errorf("gnu: %+v", e)
	}
	if _, ok := splitGNULine("abc n", 2); ok {
		t.Error("gnu with no space after the digest")
	}
}

func TestParseSize(t *testing.T) {
	for in, want := range map[string]uint64{"0": 0, "17": 17, "017": 15, "0x1F": 31, "2b": 1024, "1k": 1024,
		"1KB": 1000, "3M": 3 << 20, "1GiB": 1 << 30} {
		if n, err := parseSize(in); n != want || err != nil {
			t.Errorf("%q: %d %v", in, n, err)
		}
	}
	for _, bad := range []string{"", "x", "1q", "08", "-1", "99999999999999999999", "18446744073709551615k"} {
		if _, err := parseSize(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestNumberPrefix(t *testing.T) {
	if numberPrefix("12kB") != "12" || numberPrefix("0xffM") != "0xff" {
		t.Error("prefix")
	}
	if numberPrefix("k") != "" {
		t.Error("no digits")
	}
}

func TestLCM(t *testing.T) {
	if lcm(1, 2) != 2 || lcm(4, 8) != 8 || lcm(2, 4) != 4 || lcm(1, 1) != 1 {
		t.Error("lcm")
	}
	if lcm(3, 4) == 4 {
		t.Error("lcm of coprimes")
	}
}

func TestLittleEndianAndSignExtend(t *testing.T) {
	if littleEndian([]byte{0x68, 0x65}) != 0x6568 || littleEndian(nil) != 0 {
		t.Error("littleEndian")
	}
	if signExtend(0x80, 1) != -128 || signExtend(0x7f, 1) != 127 || signExtend(0xffff, 2) != -1 {
		t.Error("signExtend")
	}
	if signExtend(0xffff, 4) == -1 {
		t.Error("signExtend must keep a positive four-byte value")
	}
}

func TestPadding(t *testing.T) {
	if padLeft("ab", 4) != "  ab" || zeroPad("7", 3) != "007" {
		t.Error("pad")
	}
	if padLeft("abcde", 4) != "abcde" || zeroPad("1234", 3) != "1234" {
		t.Error("never truncates")
	}
}

func TestExpandBareWidth(t *testing.T) {
	got := expandBareWidth([]string{"-w", "-w8", "--width", "--width=4", "--", "-w"})
	want := []string{"--w=32", "-w8", "--width=32", "--width=4", "--", "-w"}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("%q", got)
	}
	if len(expandBareWidth(nil)) != 0 {
		t.Error("nil")
	}
}

func TestPrintableText(t *testing.T) {
	if printableText([]byte("ab\x00\n~\x7f\xff")) != "ab..~.." {
		t.Error("printable")
	}
	if printableText(nil) != "" {
		t.Error("empty")
	}
}

func BenchmarkEscapeName(b *testing.B) {
	for b.Loop() {
		escapeName("dir\\with\nnewline")
	}
}

func BenchmarkUnescapeName(b *testing.B) {
	for b.Loop() {
		_, _ = unescapeName(`dir\\with\nnewline`)
	}
}

func BenchmarkIsHex(b *testing.B) {
	for b.Loop() {
		isHex(helloMD5, 32)
	}
}

func BenchmarkParseCheckLine(b *testing.B) {
	for b.Loop() {
		parseCheckLine(helloMD5+"  some/file.txt", "MD5", 32)
	}
}

func BenchmarkSplitBSDLine(b *testing.B) {
	for b.Loop() {
		splitBSDLine("MD5 (some/file.txt) = "+helloMD5, "MD5")
	}
}

func BenchmarkSplitGNULine(b *testing.B) {
	for b.Loop() {
		splitGNULine(helloMD5+"  some/file.txt", 32)
	}
}

func BenchmarkParseSize(b *testing.B) {
	for b.Loop() {
		_, _ = parseSize("0x1fKiB")
	}
}

func BenchmarkNumberPrefix(b *testing.B) {
	for b.Loop() {
		numberPrefix("1234MiB")
	}
}

func BenchmarkLCM(b *testing.B) {
	for b.Loop() {
		lcm(4, 8)
	}
}

func BenchmarkLittleEndian(b *testing.B) {
	v := []byte{1, 2, 3, 4, 5, 6, 7, 8}
	for b.Loop() {
		littleEndian(v)
	}
}

func BenchmarkSignExtend(b *testing.B) {
	for b.Loop() {
		signExtend(0x8000, 2)
	}
}

func BenchmarkPadLeft(b *testing.B) {
	for b.Loop() {
		padLeft("104", 8)
	}
}

func BenchmarkZeroPad(b *testing.B) {
	for b.Loop() {
		zeroPad("17", 7)
	}
}

func BenchmarkExpandBareWidth(b *testing.B) {
	args := []string{"-t", "x1", "-w", "file"}
	for b.Loop() {
		expandBareWidth(args)
	}
}

func BenchmarkPrintableText(b *testing.B) {
	line := []byte("hello world\n\x00\x01\x7f\x80")
	for b.Loop() {
		printableText(line)
	}
}
