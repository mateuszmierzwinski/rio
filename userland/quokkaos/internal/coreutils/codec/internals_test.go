package codec

import (
	"bufio"
	"bytes"
	"io"
	"strings"
	"testing"
)

func TestPosixCRC(t *testing.T) {
	c := &posixCRC{}
	_, _ = c.Write([]byte("hel"))
	_, _ = c.Write([]byte("lo\n"))
	if c.Line() != "3015617425 6" {
		t.Errorf("split writes: %s", c.Line())
	}
	if (&posixCRC{}).Sum() != 4294967295 {
		t.Error("empty")
	}
}

func TestBSDAndSysVSums(t *testing.T) {
	bsd, sysv := &bsdSum{}, &sysvSum{}
	for _, w := range []interface{ Write([]byte) (int, error) }{bsd, sysv} {
		_, _ = w.Write([]byte("hello\n"))
	}
	if bsd.Line() != "36979     1" || sysv.Line() != "542 1" {
		t.Errorf("%q %q", bsd.Line(), sysv.Line())
	}
	if (&bsdSum{}).Line() != "00000     0" || (&sysvSum{}).Line() != "0 0" {
		t.Error("empty")
	}
}

func TestBlocksOf(t *testing.T) {
	if blocksOf(0, 512) != 0 || blocksOf(1, 512) != 1 || blocksOf(512, 512) != 1 || blocksOf(513, 512) != 2 {
		t.Error("blocks")
	}
}

func TestParseTypes(t *testing.T) {
	specs, err := parseTypes("ax1zd2uLoSdC")
	if err != nil || len(specs) != 6 {
		t.Fatalf("%v %d", err, len(specs))
	}
	sizes := []int{1, 1, 2, 8, 2, 1}
	for i, s := range specs {
		if s.size != sizes[i] {
			t.Errorf("spec %d size %d", i, s.size)
		}
	}
	if !specs[1].trailer || specs[0].trailer {
		t.Error("z suffix")
	}
	if specs, _ := parseTypes("d"); specs[0].size != defaultTypeSize {
		t.Error("default size")
	}
	for _, bad := range []string{"", "q", "x3", "d16", "a1", "x99999999999999999999", "f"} {
		if _, err := parseTypes(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestFieldKindsRender(t *testing.T) {
	cases := []struct {
		kind fieldKind
		v    uint64
		size int
		want string
	}{
		{namedCharKind{}, ' ', 1, "sp"}, {namedCharKind{}, 0xff, 1, "del"}, {namedCharKind{}, 0x80, 1, "nul"},
		{namedCharKind{}, 'h', 1, "h"}, {charKind{}, '\n', 1, `\n`}, {charKind{}, 0x80, 1, "200"},
		{charKind{}, 'h', 1, "h"}, {signedKind{}, 0xff, 1, "-1"}, {unsignedKind{}, 0xff, 1, "255"},
		{octalKind{}, 8, 2, "000010"}, {hexKind{}, 0xa, 4, "0000000a"},
	}
	for _, c := range cases {
		if got := c.kind.Render(c.v, c.size); got != c.want {
			t.Errorf("%T %x: %q", c.kind, c.v, got)
		}
	}
}

func TestQuantumDecoder(t *testing.T) {
	var out bytes.Buffer
	d := newQuantumDecoder(b64codec{}, false, &out)
	if _, err := d.Write([]byte("aGVs\nbG8")); err != nil || d.Finish() != nil || out.String() != "hello" {
		t.Errorf("decode: %q", out.String())
	}
	out.Reset()
	d = newQuantumDecoder(b64codec{}, false, &out)
	if _, err := d.Write([]byte("a===")); err == nil {
		t.Error("bad quantum accepted")
	}
}

func TestWrapWriter(t *testing.T) {
	var out strings.Builder
	ww := &wrapWriter{w: &out, cols: 3}
	_, _ = ww.Write([]byte("abcd"))
	_, _ = ww.Write([]byte("ef"))
	_ = ww.Finish()
	if out.String() != "abc\ndef\n" {
		t.Errorf("%q", out.String())
	}
}

func BenchmarkPosixCRC(b *testing.B) {
	data := bytes.Repeat([]byte("x"), 4096)
	for b.Loop() {
		c := &posixCRC{}
		_, _ = c.Write(data)
		c.Sum()
	}
}

func BenchmarkODLine(b *testing.B) {
	o, _ := buildOdOptions(odArgs{radix: "o", types: []string{"x1z", "d2"}}, nil)
	layoutOd(&o)
	w := bufio.NewWriter(io.Discard)
	block := []byte(odSample[:16])
	for b.Loop() {
		writeOdLines(w, o, 0, block, len(block))
	}
}
