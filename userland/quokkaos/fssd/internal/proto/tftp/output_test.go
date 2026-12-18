package tftp

import (
	"bytes"
	"testing"
)

func TestEncodeError(t *testing.T) {
	if got := encodeError(errNotFound); !bytes.Equal(got, []byte("\x00\x05\x00\x01file not found\x00")) {
		t.Fatalf("%q", got)
	}
	for _, pe := range []*protoError{errMalformed, errBadMode, errReadOnly, errAccess, errServer, errBusy, errUnknownTID} {
		if n := len(encodeError(pe)); n > 32 {
			t.Errorf("%q is %d bytes; error replies stay small", pe.msg, n)
		}
	}
}

func TestEncodeOACK(t *testing.T) {
	got := encodeOACK([]option{{"blksize", "1468"}, {"tsize", "9"}})
	if !bytes.Equal(got, []byte("\x00\x06blksize\x001468\x00tsize\x009\x00")) {
		t.Fatalf("%q", got)
	}
	if !bytes.Equal(encodeOACK(nil), []byte{0, 6}) {
		t.Fatal("empty")
	}
}

func TestPutDataHeader(t *testing.T) {
	pkt := make([]byte, 6)
	putDataHeader(pkt, 0x1234)
	if !bytes.Equal(pkt[:4], []byte{0, 3, 0x12, 0x34}) {
		t.Fatalf("%v", pkt)
	}
}

func BenchmarkEncodeError(b *testing.B) {
	for b.Loop() {
		_ = encodeError(errNotFound)
	}
}

func BenchmarkEncodeOACK(b *testing.B) {
	opts := []option{{"blksize", "1468"}, {"tsize", "33554432"}, {"windowsize", "8"}}
	for b.Loop() {
		_ = encodeOACK(opts)
	}
}

func BenchmarkPutDataHeader(b *testing.B) {
	pkt := make([]byte, 516)
	for b.Loop() {
		putDataHeader(pkt, 65535)
	}
}
