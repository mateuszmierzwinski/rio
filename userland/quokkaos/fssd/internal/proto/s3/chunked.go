package s3

import (
	"bufio"
	"bytes"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/hex"
	"hash"
	"io"
	"strconv"
	"strings"
)

// Limits of the aws-chunked framing.
const (
	chunkLineMax      = 4096 // a chunk header or trailer line
	maxTrailerLines   = 16
	chunkSigPrefix    = "chunk-signature="
	trailerSigHeader  = "x-amz-trailer-signature"
	chunkStringPrefix = "AWS4-HMAC-SHA256-PAYLOAD"
	trailerStrPrefix  = "AWS4-HMAC-SHA256-TRAILER"
)

// chunkReader decodes an aws-chunked body ("<hex size>[;chunk-signature=
// <sig>]\r\n<data>\r\n" ... a zero-size chunk, optional trailers, "\r\n").
//
// With a signing state every chunk's signature is checked against the
// chain seeded by the request's own signature; data reaches the caller as
// it streams, and the failure arrives as the read error at the end of the
// chunk — every caller writes into something it aborts on error (Create,
// a staged part), so nothing forged is ever committed. A declared trailer
// checksum is verified at the end, and the decoded length must equal
// x-amz-decoded-content-length. The signing key is zeroed when the body
// ends, well or badly.
type chunkReader struct {
	br        *bufio.Reader
	st        *signingState
	trailer   *checksumSpec
	needTrail bool
	remaining int64
	chunkSum  hash.Hash
	chunkSig  string
	total     int64
	declared  int64
	done      bool
	err       error
}

// newChunkReader decodes body. st is nil for an unsigned stream; trailer
// is the checksum x-amz-trailer announced (nil for none).
func newChunkReader(body io.Reader, st *signingState, trailer *checksumSpec, declared int64, needTrail bool) *chunkReader {
	return &chunkReader{
		br: bufio.NewReaderSize(body, chunkLineMax), st: st, trailer: trailer,
		declared: declared, chunkSum: sha256.New(), needTrail: needTrail,
	}
}

func (c *chunkReader) Read(p []byte) (int, error) {
	if c.err != nil {
		return 0, c.err
	}
	if c.remaining == 0 {
		if err := c.nextChunk(); err != nil {
			return 0, c.fail(err)
		}
		if c.done {
			c.err = io.EOF
			c.zero()
			return 0, io.EOF
		}
	}
	n, err := c.br.Read(p[:min(int64(len(p)), c.remaining)])
	c.consume(p[:n])
	if err == nil && c.remaining == 0 {
		err = c.endChunk()
	}
	if err != nil {
		return n, c.fail(err)
	}
	return n, nil
}

// consume accounts for n decoded bytes of the current chunk.
func (c *chunkReader) consume(b []byte) {
	c.remaining -= int64(len(b))
	c.total += int64(len(b))
	c.chunkSum.Write(b)
	if c.trailer != nil {
		c.trailer.hash.Write(b)
	}
}

// fail ends the body with err (a cut body becomes IncompleteBody) and
// zeroes the key.
func (c *chunkReader) fail(err error) error {
	if err == io.EOF || isBodyCut(err) {
		err = errIncompleteBody
	}
	c.err = err
	c.zero()
	return err
}

func (c *chunkReader) zero() {
	if c.st != nil {
		zeroBytes(c.st.key)
	}
}

// nextChunk reads a chunk header; a zero-size chunk ends the body.
func (c *chunkReader) nextChunk() error {
	line, err := c.readLine()
	if err != nil {
		return err
	}
	size, sig, err := parseChunkHeader(line, c.st != nil)
	if err != nil {
		return err
	}
	if size > c.declared-c.total {
		return errChunkMalformed
	}
	c.remaining, c.chunkSig = size, sig
	c.chunkSum.Reset()
	if size == 0 {
		return c.finish()
	}
	return nil
}

// endChunk checks the CRLF after a chunk's data and its signature.
func (c *chunkReader) endChunk() error {
	line, err := c.readLine()
	if err != nil {
		return err
	}
	if line != "" {
		return errChunkMalformed
	}
	return c.verifyChunk()
}

// finish handles the final chunk: its signature, the trailers, the length.
func (c *chunkReader) finish() error {
	if err := c.verifyChunk(); err != nil {
		return err
	}
	if err := c.readTrailers(); err != nil {
		return err
	}
	if c.total != c.declared {
		return errIncompleteBody
	}
	c.done = true
	return nil
}

// verifyChunk checks the current chunk's signature against the chain.
func (c *chunkReader) verifyChunk() error {
	if c.st == nil {
		return nil
	}
	sts := chunkStringToSign(c.st, hex.EncodeToString(c.chunkSum.Sum(nil)))
	return c.checkChained(sts, c.chunkSig)
}

// checkChained compares one chained signature and advances the chain.
func (c *chunkReader) checkChained(sts, got string) error {
	want := hex.EncodeToString(hmacSHA256(c.st.key, sts))
	if !hmac.Equal([]byte(want), []byte(got)) {
		return errChunkSignature
	}
	c.st.prevSig = want
	return nil
}

// readTrailers reads the trailer lines up to the empty line: the announced
// checksum, which must match the decoded data, and with a signed stream
// the trailer signature over them.
func (c *chunkReader) readTrailers() error {
	var signedPart strings.Builder
	sig := ""
	for i := 0; ; i++ {
		line, err := c.readLine()
		if err != nil || i > maxTrailerLines {
			return errChunkMalformed
		}
		if line == "" {
			break
		}
		name, value, ok := strings.Cut(line, ":")
		if !ok {
			return errChunkMalformed
		}
		name, value = strings.ToLower(strings.TrimSpace(name)), strings.TrimSpace(value)
		if name == trailerSigHeader {
			sig = value
			continue
		}
		signedPart.WriteString(name + ":" + value + "\n")
		c.acceptTrailer(name, value)
	}
	return c.checkTrailers(signedPart.String(), sig)
}

// acceptTrailer records the value of the announced checksum trailer.
func (c *chunkReader) acceptTrailer(name, value string) {
	if c.trailer != nil && name == c.trailer.header {
		c.trailer.want = value
	}
}

// checkTrailers verifies the trailer signature (signed trailer streams)
// and the announced checksum.
func (c *chunkReader) checkTrailers(canonical, sig string) error {
	if c.needTrail && c.st != nil {
		sum := sha256.Sum256([]byte(canonical))
		sts := trailerStringToSign(c.st, hex.EncodeToString(sum[:]))
		if err := c.checkChained(sts, sig); err != nil {
			return err
		}
	}
	if c.trailer != nil && !checksumMatches(c.trailer) {
		return errBadDigest
	}
	return nil
}

// readLine reads one CRLF-terminated line, at most chunkLineMax bytes.
func (c *chunkReader) readLine() (string, error) {
	b, err := c.br.ReadSlice('\n')
	if err != nil {
		if err == bufio.ErrBufferFull {
			return "", errChunkMalformed
		}
		return "", err
	}
	line, ok := bytes.CutSuffix(b, []byte("\r\n"))
	if !ok {
		return "", errChunkMalformed
	}
	return string(line), nil
}

// parseChunkHeader reads "<hex size>[;chunk-signature=<sig>]"; a signed
// stream requires the signature, an unsigned one refuses extensions.
func parseChunkHeader(line string, signed bool) (int64, string, error) {
	sizeHex, ext, hasExt := strings.Cut(line, ";")
	if sizeHex == "" || len(sizeHex) > 15 {
		return 0, "", errChunkMalformed
	}
	size, err := strconv.ParseInt(sizeHex, 16, 64)
	if err != nil || size < 0 {
		return 0, "", errChunkMalformed
	}
	if !signed {
		if hasExt {
			return 0, "", errChunkMalformed
		}
		return size, "", nil
	}
	sig, ok := strings.CutPrefix(ext, chunkSigPrefix)
	if !ok || !isLowerHex(sig, sha256.Size*2) {
		return 0, "", errChunkMalformed
	}
	return size, sig, nil
}

// chunkStringToSign is the string a chunk's signature covers.
func chunkStringToSign(st *signingState, chunkHash string) string {
	return chunkStringPrefix + "\n" + st.amzDate + "\n" + st.scope + "\n" + st.prevSig + "\n" +
		emptySHA256 + "\n" + chunkHash
}

// trailerStringToSign is the string the trailer signature covers.
func trailerStringToSign(st *signingState, trailerHash string) string {
	return trailerStrPrefix + "\n" + st.amzDate + "\n" + st.scope + "\n" + st.prevSig + "\n" + trailerHash
}
