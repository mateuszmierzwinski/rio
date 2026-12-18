package s3

import (
	"bytes"
	"crypto/sha1" // #nosec G505 -- x-amz-checksum-sha1 is the client's choice of integrity check
	"crypto/sha256"
	"encoding/base64"
	"hash"
	"hash/crc32"
	"hash/crc64"
	"io"
	"net/http"
	"strconv"
	"strings"
)

// crc64NVMEPoly is CRC-64/NVME's polynomial, reflected (as hash/crc64 takes it).
const crc64NVMEPoly = 0x9a6c9329ac4bc9b5

// The x-amz-checksum-* algorithms (Rule 6.3: named structs, not funcs).
type (
	crc32Kind     struct{}
	crc32cKind    struct{}
	crc64nvmeKind struct{}
	sha1Kind      struct{}
	sha256Kind    struct{}
)

func (crc32Kind) newHash() hash.Hash  { return crc32.NewIEEE() }
func (crc32cKind) newHash() hash.Hash { return crc32.New(crc32.MakeTable(crc32.Castagnoli)) }
func (crc64nvmeKind) newHash() hash.Hash {
	return crc64.New(crc64.MakeTable(crc64NVMEPoly))
}

// nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-sha1
func (sha1Kind) newHash() hash.Hash   { return sha1.New() } // #nosec G401 -- client-chosen checksum
func (sha256Kind) newHash() hash.Hash { return sha256.New() }

// checksumKinds is the algorithms by the suffix of their header name.
var checksumKinds = map[string]checksumKind{
	"crc32":     crc32Kind{},
	"crc32c":    crc32cKind{},
	"crc64nvme": crc64nvmeKind{},
	"sha1":      sha1Kind{},
	"sha256":    sha256Kind{},
}

// checksumNames is checksumKinds' keys in a fixed order.
var checksumNames = []string{"crc32", "crc32c", "crc64nvme", "sha1", "sha256"}

// checksumHeaderPrefix starts every x-amz-checksum-<algorithm> header.
const checksumHeaderPrefix = "x-amz-checksum-"

// newChecksumSpec is the checksum a header (or trailer) name announces.
func newChecksumSpec(header string) (*checksumSpec, error) {
	name := strings.ToLower(strings.TrimSpace(header))
	alg, ok := strings.CutPrefix(name, checksumHeaderPrefix)
	kind, known := checksumKinds[alg]
	if !ok || !known {
		return nil, errUnsupportedChecksum
	}
	return &checksumSpec{header: name, hash: kind.newHash()}, nil
}

// checksumMatches reports whether the data hashed so far has the base64
// checksum the client announced.
func checksumMatches(cs *checksumSpec) bool {
	want, err := base64.StdEncoding.DecodeString(cs.want)
	return err == nil && bytes.Equal(want, cs.hash.Sum(nil))
}

// headerChecksum is a checksum sent as a header with the request (nil if
// none): it is checked as the body is read.
func headerChecksum(h http.Header) (*checksumSpec, error) {
	for _, alg := range checksumNames {
		v := h.Get(checksumHeaderPrefix + alg)
		if v == "" {
			continue
		}
		cs, err := newChecksumSpec(checksumHeaderPrefix + alg)
		if err != nil {
			return nil, err
		}
		cs.want = v
		return cs, nil
	}
	return nil, nil
}

// trailerChecksum is the checksum x-amz-trailer announces (nil if none).
func trailerChecksum(h http.Header) (*checksumSpec, error) {
	t := h.Get("X-Amz-Trailer")
	if t == "" {
		return nil, nil
	}
	return newChecksumSpec(t)
}

// digestReader passes a body through while hashing it, and turns its end
// into fail when the hash is not want — so a reader that copies into a
// Create or a staged part sees an error instead of io.EOF and aborts.
type digestReader struct {
	r    io.Reader
	h    hash.Hash
	want []byte
	fail *s3Error
	err  error
}

func (d *digestReader) Read(p []byte) (int, error) {
	if d.err != nil {
		return 0, d.err
	}
	n, err := d.r.Read(p)
	d.h.Write(p[:n])
	if err == io.EOF && !bytes.Equal(d.h.Sum(nil), d.want) {
		err = d.fail
	}
	if err != nil {
		d.err = err
	}
	return n, err
}

// newSHA256Reader checks the body against x-amz-content-sha256.
func newSHA256Reader(r io.Reader, want []byte) io.Reader {
	return &digestReader{r: r, h: sha256.New(), want: want, fail: errSHAMismatch}
}

// newChecksumReader checks the body against an x-amz-checksum-* header.
func newChecksumReader(r io.Reader, cs *checksumSpec) (io.Reader, error) {
	want, err := base64.StdEncoding.DecodeString(cs.want)
	if err != nil {
		return nil, errInvalidDigest
	}
	return &digestReader{r: r, h: cs.hash, want: want, fail: errBadDigest}, nil
}

// limitedBody is a body that may decode to at most left bytes; one more
// is EntityTooLarge rather than a silent cut.
type limitedBody struct {
	r    io.Reader
	left int64
}

func (l *limitedBody) Read(p []byte) (int, error) {
	if int64(len(p)) > l.left+1 {
		p = p[:l.left+1]
	}
	n, err := l.r.Read(p)
	if int64(n) > l.left {
		return 0, errEntityTooLarge
	}
	l.left -= int64(n)
	return n, err
}

// openBody is the request's body as the handlers read it: decoded from
// aws-chunked when streamed, verified against the payload hash and any
// checksum, and bounded. It answers the decoded size (-1 when unknown).
func openBody(r *http.Request, spec payloadSpec) (io.Reader, int64, error) {
	if isStreaming(spec.mode) {
		return openStream(r, spec)
	}
	var body io.Reader = r.Body
	if spec.mode == payloadSHA256 {
		body = newSHA256Reader(body, spec.sha256)
	}
	cs, err := headerChecksum(r.Header)
	if err != nil || cs == nil {
		return body, r.ContentLength, err
	}
	body, err = newChecksumReader(body, cs)
	return body, r.ContentLength, err
}

// isStreaming reports whether a payload mode is aws-chunked.
func isStreaming(m payloadMode) bool {
	return m == payloadStreamSigned || m == payloadStreamSignedTrailer || m == payloadStreamUnsignedTrailer
}

// openStream is an aws-chunked body: x-amz-decoded-content-length is
// required, and a trailer checksum is taken when the mode carries one.
func openStream(r *http.Request, spec payloadSpec) (io.Reader, int64, error) {
	dl := r.Header.Get("X-Amz-Decoded-Content-Length")
	declared, err := strconv.ParseInt(dl, 10, 64)
	if !allDigits(dl) || err != nil {
		return nil, 0, errMissingDecodedLen
	}
	needTrail := spec.mode != payloadStreamSigned
	var trailer *checksumSpec
	if needTrail {
		if trailer, err = trailerChecksum(r.Header); err != nil {
			return nil, 0, err
		}
	}
	var body io.Reader = newChunkReader(r.Body, spec.signing, trailer, declared, needTrail)
	cs, err := headerChecksum(r.Header)
	if err != nil || cs == nil {
		return body, declared, err
	}
	body, err = newChecksumReader(body, cs)
	return body, declared, err
}

// bodyWithin is the request body bounded to limit decoded bytes: a
// declared size past it is EntityTooLarge before a byte is read, and an
// undeclared one is cut off at the first byte too many.
func bodyWithin(c *call, limit int64) (io.Reader, error) {
	if c.bodySize > limit {
		return nil, errEntityTooLarge
	}
	return &limitedBody{r: c.body, left: limit}, nil
}
