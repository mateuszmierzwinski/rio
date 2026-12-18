package shell

import (
	"bufio"
	"errors"
	"io"
	"reflect"
	"strings"
	"testing"
)

const tenLines = "a\nb\nc\nd\ne\nf\ng\nh\ni\nj\n"

func TestIsTextOption(t *testing.T) {
	for _, c := range []struct {
		word string
		tail bool
		want bool
	}{
		{"-n", false, true}, {"-5", false, true}, {"+5", true, true}, {"+5", false, false},
		{"-", false, false}, {"--", true, false}, {"file", true, false}, {"+x", true, false}, {"", true, false},
	} {
		if got := isTextOption(c.word, c.tail); got != c.want {
			t.Errorf("%q tail=%v: %v", c.word, c.tail, got)
		}
	}
}

func TestIsDigits(t *testing.T) {
	for s, want := range map[string]bool{"0": true, "123": true, "": false, "1a": false, "-1": false, " 1": false} {
		if isDigits(s) != want {
			t.Errorf("%q", s)
		}
	}
}

func TestParseCount(t *testing.T) {
	if n, from, err := parseCount("+7", true); err != nil || n != 7 || !from {
		t.Errorf("+7 tail: %d %v %v", n, from, err)
	}
	if n, from, err := parseCount("+7", false); err != nil || n != 7 || from {
		t.Errorf("+7 head: %d %v %v", n, from, err)
	}
	for _, bad := range []string{"", "-3", "x", "+", "99999999999999999999"} {
		if _, _, err := parseCount(bad, true); !errors.Is(err, errBadCount) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func TestParseTextArgs(t *testing.T) {
	o, err := parseTextArgs([]string{"-n", "+3", "-f", "-v", "--", "-x"}, true)
	want := textOptions{count: 3, fromStart: true, follow: true, headers: true, files: []string{"-x"}}
	if err != nil || !reflect.DeepEqual(o, want) {
		t.Fatalf("%+v %v", o, err)
	}
	if o, _ := parseTextArgs([]string{"-c5", "a", "b"}, false); o.count != 5 || !o.bytes || !o.headers {
		t.Errorf("-c5 a b: %+v", o)
	}
	if o, _ := parseTextArgs(nil, false); o.count != 10 || len(o.files) != 0 {
		t.Errorf("defaults: %+v", o)
	}
	for _, bad := range [][]string{{"-n"}, {"-z"}, {"-fx"}, {"-n", "q"}} {
		if _, err := parseTextArgs(bad, true); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
	if _, err := parseTextArgs([]string{"-f"}, false); !errors.Is(err, errBadOption) {
		t.Errorf("head -f: %v", err)
	}
}

func TestCopyLines(t *testing.T) {
	var out strings.Builder
	if err := copyLines(&out, bufio.NewReader(strings.NewReader("a\nb\nc")), 2); err != nil || out.String() != "a\nb\n" {
		t.Errorf("%q %v", out.String(), err)
	}
	out.Reset()
	if err := copyLines(&out, bufio.NewReader(strings.NewReader("a\nb")), 5); err != nil || out.String() != "a\nb" {
		t.Errorf("short input: %q %v", out.String(), err)
	}
	if err := copyLines(failingWriter{}, bufio.NewReader(strings.NewReader("a\n")), 1); err == nil {
		t.Error("a failed write was not reported")
	}
}

// failingWriter refuses every write, as a closed pipe does.
type failingWriter struct{}

func (failingWriter) Write([]byte) (int, error) { return 0, io.ErrClosedPipe }

func TestSkipLines(t *testing.T) {
	r := bufio.NewReader(strings.NewReader("a\nb\nc\n"))
	if err := skipLines(r, 2); err != nil {
		t.Fatal(err)
	}
	if rest, _ := io.ReadAll(r); string(rest) != "c\n" {
		t.Errorf("%q", rest)
	}
	if err := skipLines(bufio.NewReader(strings.NewReader("a")), 5); err != nil {
		t.Errorf("past the end: %v", err)
	}
}

func TestIgnoreEOF(t *testing.T) {
	if ignoreEOF(io.EOF) != nil || ignoreEOF(nil) != nil || ignoreEOF(io.ErrClosedPipe) == nil {
		t.Error("ignoreEOF")
	}
}

func TestLastLines(t *testing.T) {
	got, err := lastLines(bufio.NewReader(strings.NewReader(tenLines)), 2)
	if err != nil || len(got) != 2 || string(got[0]) != "i\n" || string(got[1]) != "j\n" {
		t.Errorf("%q %v", got, err)
	}
	if got, _ := lastLines(bufio.NewReader(strings.NewReader(tenLines)), 0); len(got) != 0 {
		t.Errorf("zero lines: %q", got)
	}
	if got, _ := lastLines(bufio.NewReader(strings.NewReader("x")), 3); len(got) != 1 || string(got[0]) != "x" {
		t.Errorf("no newline: %q", got)
	}
}

func TestLastBytes(t *testing.T) {
	big := strings.Repeat("0123456789", 10000)
	if got, err := lastBytes(strings.NewReader(big), 3); err != nil || string(got) != "789" {
		t.Errorf("%q %v", got, err)
	}
	if got, _ := lastBytes(strings.NewReader("ab"), 5); string(got) != "ab" {
		t.Errorf("short: %q", got)
	}
	if got, _ := lastBytes(strings.NewReader("ab"), 0); len(got) != 0 {
		t.Errorf("zero: %q", got)
	}
}

func TestLastLinesOffset(t *testing.T) {
	r := strings.NewReader(tenLines)
	end := int64(len(tenLines))
	for n, want := range map[int64]int64{0: end, 1: 18, 2: 16, 10: 0, 50: 0} {
		if got, err := lastLinesOffset(r, end, n); err != nil || got != want {
			t.Errorf("n=%d: %d %v, want %d", n, got, err, want)
		}
	}
	long := strings.Repeat("x", 9000) + "\n" + strings.Repeat("y", 9000)
	if got, _ := lastLinesOffset(strings.NewReader(long), int64(len(long)), 1); got != 9001 {
		t.Errorf("across blocks, no final newline: %d", got)
	}
	if _, err := lastLinesOffset(errReaderAt{}, 10, 1); err == nil {
		t.Error("a read error was not reported")
	}
}

// errReaderAt fails every read.
type errReaderAt struct{}

func (errReaderAt) ReadAt([]byte, int64) (int, error) { return 0, io.ErrUnexpectedEOF }

func BenchmarkIsTextOption(b *testing.B) {
	for b.Loop() {
		isTextOption("-n", true)
	}
}

func BenchmarkIsDigits(b *testing.B) {
	for b.Loop() {
		isDigits("123456")
	}
}

func BenchmarkParseCount(b *testing.B) {
	for b.Loop() {
		_, _, _ = parseCount("+1234", true)
	}
}

func BenchmarkCopyLines(b *testing.B) {
	for b.Loop() {
		_ = copyLines(io.Discard, bufio.NewReader(strings.NewReader(tenLines)), 5)
	}
}

func BenchmarkSkipLines(b *testing.B) {
	for b.Loop() {
		_ = skipLines(bufio.NewReader(strings.NewReader(tenLines)), 5)
	}
}

func BenchmarkIgnoreEOF(b *testing.B) {
	for b.Loop() {
		_ = ignoreEOF(io.EOF)
	}
}

func BenchmarkLastLines(b *testing.B) {
	for b.Loop() {
		_, _ = lastLines(bufio.NewReader(strings.NewReader(tenLines)), 3)
	}
}

func BenchmarkLastBytes(b *testing.B) {
	for b.Loop() {
		_, _ = lastBytes(strings.NewReader(tenLines), 3)
	}
}

func BenchmarkLastLinesOffset(b *testing.B) {
	r := strings.NewReader(tenLines)
	for b.Loop() {
		_, _ = lastLinesOffset(r, int64(len(tenLines)), 3)
	}
}

// zeroRefusingWriter fails a write of nothing, as this kernel's pipe did.
type zeroRefusingWriter struct{ strings.Builder }

func (z *zeroRefusingWriter) Write(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, io.ErrShortWrite
	}
	return z.Builder.Write(p)
}

func TestWriteSomeNeverWritesNothing(t *testing.T) {
	var z zeroRefusingWriter
	if writeSome(&z, nil) != nil || writeSome(&z, []byte("x")) != nil || z.String() != "x" {
		t.Fatal("writeSome")
	}
	if writeSome(failingWriter{}, []byte("x")) == nil {
		t.Fatal("a failed write was not reported")
	}
	var out zeroRefusingWriter
	if err := copyLines(&out, bufio.NewReader(strings.NewReader("a\n")), 3); err != nil || out.String() != "a\n" {
		t.Fatalf("copyLines past the end wrote nothing and failed: %v", err)
	}
}

func BenchmarkWriteSome(b *testing.B) {
	p := []byte("line\n")
	for b.Loop() {
		_ = writeSome(io.Discard, p)
	}
}
