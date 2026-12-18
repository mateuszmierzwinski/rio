package tftp

import (
	"bytes"
	"io"
	"strings"
	"testing"
	"testing/iotest"
)

func TestNetasciiConverts(t *testing.T) {
	got, err := io.ReadAll(newNetasciiReader(strings.NewReader("a\nb\rc\r\nd")))
	if err != nil || string(got) != "a\r\nb\r\x00c\r\x00\r\nd" {
		t.Fatalf("%q %v", got, err)
	}
}

func TestNetasciiSplitsAcrossReads(t *testing.T) {
	r := newNetasciiReader(strings.NewReader("\n\n\r"))
	var out bytes.Buffer
	buf := make([]byte, 1)
	for {
		n, err := r.Read(buf)
		out.Write(buf[:n])
		if err == io.EOF {
			break
		}
		if err != nil {
			t.Fatal(err)
		}
	}
	if out.String() != "\r\n\r\n\r\x00" {
		t.Fatalf("%q", out.String())
	}
}

func TestNetasciiPassesErrors(t *testing.T) {
	_, err := io.ReadAll(newNetasciiReader(iotest.ErrReader(io.ErrUnexpectedEOF)))
	if err != io.ErrUnexpectedEOF {
		t.Fatalf("%v", err)
	}
	if err := iotest.TestReader(newNetasciiReader(strings.NewReader("plain text")), []byte("plain text")); err != nil {
		t.Fatal(err)
	}
}

func BenchmarkNetasciiRead(b *testing.B) {
	text := strings.Repeat("console=ttyS0 root=/dev/nfs\n", 64)
	buf := make([]byte, 512)
	for b.Loop() {
		r := newNetasciiReader(strings.NewReader(text))
		for {
			if _, err := r.Read(buf); err != nil {
				break
			}
		}
	}
}
