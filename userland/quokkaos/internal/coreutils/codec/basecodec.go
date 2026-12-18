package codec

import (
	"encoding/base32"
	"encoding/base64"
	"io"
	"strings"
)

// The alphabets, padding included, that decoding keeps.
const (
	base64Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/="
	base32Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567="
)

// b64codec is RFC 4648 base64 with padding, what base64 writes.
type b64codec struct{}

// NewEncoder is encoding/base64's streaming encoder.
func (b64codec) NewEncoder(w io.Writer) io.WriteCloser {
	return base64.NewEncoder(base64.StdEncoding, w)
}

// Quantum is four characters (three bytes).
func (b64codec) Quantum() int { return 4 }

// DecodeQuantum decodes four characters.
func (b64codec) DecodeQuantum(dst, src []byte) (int, error) {
	return base64.StdEncoding.Decode(dst, src)
}

// InAlphabet is whether c is a base64 character or '='.
func (b64codec) InAlphabet(c byte) bool { return strings.IndexByte(base64Alphabet, c) >= 0 }

// b32codec is RFC 4648 base32 with padding, what base32 writes.
type b32codec struct{}

// NewEncoder is encoding/base32's streaming encoder.
func (b32codec) NewEncoder(w io.Writer) io.WriteCloser {
	return base32.NewEncoder(base32.StdEncoding, w)
}

// Quantum is eight characters (five bytes).
func (b32codec) Quantum() int { return 8 }

// DecodeQuantum decodes eight characters.
func (b32codec) DecodeQuantum(dst, src []byte) (int, error) {
	return base32.StdEncoding.Decode(dst, src)
}

// InAlphabet is whether c is a base32 character or '='.
func (b32codec) InAlphabet(c byte) bool { return strings.IndexByte(base32Alphabet, c) >= 0 }

// wrapWriter breaks what is written into lines of cols characters, the
// encoders' -w; cols 0 writes it through unbroken.
type wrapWriter struct {
	w    io.Writer
	cols int64
	col  int64
}

// Write writes p, a newline after every cols characters.
func (ww *wrapWriter) Write(p []byte) (int, error) {
	if ww.cols == 0 {
		return ww.w.Write(p)
	}
	written := 0
	for len(p) > 0 {
		chunk := p[:min(int64(len(p)), ww.cols-ww.col)]
		n, err := ww.w.Write(chunk)
		written += n
		if err != nil {
			return written, err
		}
		p, ww.col = p[n:], ww.col+int64(n)
		if err := ww.endLineIfFull(); err != nil {
			return written, err
		}
	}
	return written, nil
}

// endLineIfFull writes the newline once a line holds cols characters.
func (ww *wrapWriter) endLineIfFull() error {
	if ww.col < ww.cols {
		return nil
	}
	ww.col = 0
	_, err := io.WriteString(ww.w, "\n")
	return err
}

// Finish ends a last, partial line, as GNU does unless the output is one
// unbroken line.
func (ww *wrapWriter) Finish() error {
	if ww.cols == 0 || ww.col == 0 {
		return nil
	}
	ww.col = 0
	_, err := io.WriteString(ww.w, "\n")
	return err
}

// quantumDecoder decodes base64 or base32 text a quantum at a time:
// newlines are skipped, other characters outside the alphabet skipped with
// ignore (-i) and an error otherwise. A short last quantum is padded, as
// GNU accepts input without its padding.
type quantumDecoder struct {
	codec  blockCodec
	ignore bool
	out    io.Writer
	q      []byte
	buf    []byte
}

// newQuantumDecoder is a decoder writing to out.
func newQuantumDecoder(codec blockCodec, ignore bool, out io.Writer) *quantumDecoder {
	return &quantumDecoder{codec: codec, ignore: ignore, out: out,
		q: make([]byte, 0, codec.Quantum()), buf: make([]byte, codec.Quantum())}
}

// Write decodes p's characters.
func (d *quantumDecoder) Write(p []byte) (int, error) {
	for i, c := range p {
		if err := d.take(c); err != nil {
			return i, err
		}
	}
	return len(p), nil
}

// take is one input character.
func (d *quantumDecoder) take(c byte) error {
	switch {
	case c == '\n':
		return nil
	case d.codec.InAlphabet(c):
		d.q = append(d.q, c)
		if len(d.q) == cap(d.q) {
			return d.flush()
		}
		return nil
	case d.ignore:
		return nil
	}
	_ = d.Finish()
	return errInvalidInput
}

// flush decodes the full quantum held.
func (d *quantumDecoder) flush() error {
	n, err := d.codec.DecodeQuantum(d.buf, d.q)
	d.q = d.q[:0]
	if err != nil {
		return errInvalidInput
	}
	_, err = d.out.Write(d.buf[:n])
	return err
}

// Finish decodes a last quantum short of its padding.
func (d *quantumDecoder) Finish() error {
	if len(d.q) == 0 {
		return nil
	}
	for len(d.q) < cap(d.q) {
		d.q = append(d.q, '=')
	}
	return d.flush()
}
