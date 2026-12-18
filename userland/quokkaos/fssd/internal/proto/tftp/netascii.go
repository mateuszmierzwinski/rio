package tftp

import (
	"bufio"
	"io"
)

// netasciiReader converts a file to netascii as it is read: LF → CR LF,
// CR → CR NUL. The second byte of an expansion that did not fit the
// caller's buffer is held for the next Read.
type netasciiReader struct {
	src        *bufio.Reader
	pending    byte
	hasPending bool
}

// newNetasciiReader reads r converted to netascii.
func newNetasciiReader(r io.Reader) io.Reader {
	return &netasciiReader{src: bufio.NewReader(r)}
}

// Read fills p with converted bytes; it reports the source's error only
// once nothing converted is left to return.
func (r *netasciiReader) Read(p []byte) (int, error) {
	n := 0
	for n < len(p) {
		if r.hasPending {
			p[n], r.hasPending = r.pending, false
			n++
			continue
		}
		c, err := r.src.ReadByte()
		if err != nil {
			return n, nilIfSome(n, err)
		}
		p[n], r.pending, r.hasPending = expandNetascii(c)
		n++
	}
	return n, nil
}
