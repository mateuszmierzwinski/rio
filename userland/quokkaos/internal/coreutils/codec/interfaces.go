package codec

import "io"

// blockCodec is an RFC 4648 encoding as base64 and base32 use it: the
// encoder streams, and decoding goes one quantum (4 or 8 characters) at a
// time so padded chunks may follow each other as GNU accepts.
type blockCodec interface {
	// NewEncoder encodes what is written into w; Close flushes the tail.
	NewEncoder(w io.Writer) io.WriteCloser
	// Quantum is the characters of one decoding unit.
	Quantum() int
	// DecodeQuantum decodes one full (possibly padded) quantum into dst.
	DecodeQuantum(dst, src []byte) (int, error)
	// InAlphabet is whether c belongs to the encoding, padding included.
	InAlphabet(c byte) bool
}

// checksummer is sum's or cksum's algorithm: it sees the input as a
// stream and then gives the numbers the command prints before the name.
type checksummer interface {
	io.Writer
	// Line is the "CHECKSUM SIZE" part of the output line.
	Line() string
}

// fieldKind is one od -t letter: how wide its field is and how a value
// of a given size reads.
type fieldKind interface {
	// Sized is whether the letter takes a size (d4, xC); a and c do not.
	Sized() bool
	// Width is the widest rendering of a value of size bytes.
	Width(size int) int
	// Render is one value, read little-endian from size bytes.
	Render(v uint64, size int) string
}
