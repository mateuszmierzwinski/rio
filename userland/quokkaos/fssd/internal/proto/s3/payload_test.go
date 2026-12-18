package s3

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"net/http"
	"strconv"
	"strings"
	"testing"
	"time"
)

// chunkedPut uploads data as a signed aws-chunked stream; tamper may change
// the encoded body before it is sent.
func (h *harness) chunkedPut(path string, data []byte, chunk int, tamper func([]byte) []byte) (int, []byte) {
	h.t.Helper()
	hdr := http.Header{"Content-Encoding": {"aws-chunked"}, "X-Amz-Decoded-Content-Length": {strconv.Itoa(len(data))}}
	req, seed := h.newSigned("PUT", path, nil, nil, hdr, signOpts{payload: streamSigned})
	amzDate := req.Header.Get("X-Amz-Date")
	when, _ := time.Parse(amzDateLayout, amzDate)
	scope := signOpts{}.scope(when)
	key := deriveSigningKey([]byte(aliceSecret), scope)
	body := chunkedBody(data, chunk, seed, key, amzDate, scopeString(scope))
	if tamper != nil {
		body = tamper(body)
	}
	req.Body = io.NopCloser(bytes.NewReader(body))
	req.ContentLength = int64(len(body))
	st, b, _ := h.send(req)
	return st, b
}

func TestChunkedPutEndToEnd(t *testing.T) {
	h := newHarness(t, nil)
	data := bytes.Repeat([]byte("0123456789abcdef"), 5000)
	st, body := h.chunkedPut("/photos/chunked.bin", data, 8192, nil)
	mustStatus(t, "chunked put", st, body, 200, "")
	if got, _ := h.file("photos", "chunked.bin"); got != string(data) {
		t.Fatalf("stored %d bytes; want %d", len(got), len(data))
	}
}

func TestChunkedPutTamperedLeavesNothing(t *testing.T) {
	h := newHarness(t, nil)
	data := bytes.Repeat([]byte("z"), 30000)
	st, body := h.chunkedPut("/photos/new/t.bin", data, 8192, func(b []byte) []byte {
		i := bytes.LastIndex(b, []byte("zzzz"))
		b[i] = 'y'
		return b
	})
	mustStatus(t, "tampered chunk", st, body, 403, "SignatureDoesNotMatch")
	if _, ok := h.file("photos", "new/t.bin"); ok {
		t.Fatal("tampered upload committed")
	}
	if _, ok := h.file("photos", "new"); ok {
		t.Fatal("tampered upload left its folder behind")
	}
}

func TestChunkedPutWrongDecodedLength(t *testing.T) {
	h := newHarness(t, nil)
	hdr := http.Header{"Content-Encoding": {"aws-chunked"}, "X-Amz-Decoded-Content-Length": {"5"}}
	req, seed := h.newSigned("PUT", "/photos/l.bin", nil, nil, hdr, signOpts{payload: streamSigned})
	amzDate := req.Header.Get("X-Amz-Date")
	when, _ := time.Parse(amzDateLayout, amzDate)
	scope := signOpts{}.scope(when)
	body := chunkedBody([]byte("123"), 8, seed, deriveSigningKey([]byte(aliceSecret), scope), amzDate, scopeString(scope))
	req.Body, req.ContentLength = io.NopCloser(bytes.NewReader(body)), int64(len(body))
	st, b, _ := h.send(req)
	mustStatus(t, "short decoded length", st, b, 400, "IncompleteBody")
}

func TestUnsignedTrailerPut(t *testing.T) {
	h := newHarness(t, nil)
	send := func(trailer string) (int, []byte) {
		hdr := http.Header{"Content-Encoding": {"aws-chunked"}, "X-Amz-Decoded-Content-Length": {"5"}, "X-Amz-Trailer": {"x-amz-checksum-crc32"}}
		body := "5\r\nhello\r\n0\r\nx-amz-checksum-crc32:" + trailer + "\r\n\r\n"
		req, _ := h.newSigned("PUT", "/photos/tr.txt", nil, nil, hdr, signOpts{payload: streamUnsignedTrailer})
		req.Body, req.ContentLength = io.NopCloser(strings.NewReader(body)), int64(len(body))
		st, b, _ := h.send(req)
		return st, b
	}
	st, body := send("AAAAAA==")
	mustStatus(t, "bad trailer checksum", st, body, 400, "BadDigest")
	if _, ok := h.file("photos", "tr.txt"); ok {
		t.Fatal("committed despite a bad trailer checksum")
	}
	st, body = send("NhCmhg==")
	mustStatus(t, "trailer put", st, body, 200, "")
	if got, _ := h.file("photos", "tr.txt"); got != "hello" {
		t.Fatalf("stored %q", got)
	}
}

func TestSignedTrailerPut(t *testing.T) {
	h := newHarness(t, nil)
	hdr := http.Header{"Content-Encoding": {"aws-chunked"}, "X-Amz-Decoded-Content-Length": {"5"}, "X-Amz-Trailer": {"x-amz-checksum-crc32"}}
	req, seed := h.newSigned("PUT", "/photos/st.txt", nil, nil, hdr, signOpts{payload: streamSignedTrailer})
	amzDate := req.Header.Get("X-Amz-Date")
	when, _ := time.Parse(amzDateLayout, amzDate)
	scope := signOpts{}.scope(when)
	st := &signingState{key: deriveSigningKey([]byte(aliceSecret), scope), amzDate: amzDate, scope: scopeString(scope), prevSig: seed}
	body := signedChunk(st, "hello") + signedChunk(st, "")
	trailer := "x-amz-checksum-crc32:NhCmhg==\n"
	sum := sha256.Sum256([]byte(trailer))
	tsig := hex.EncodeToString(hmacSHA256(st.key, trailerStringToSign(st, hex.EncodeToString(sum[:]))))
	body = strings.TrimSuffix(body, "\r\n") + "x-amz-checksum-crc32:NhCmhg==\r\nx-amz-trailer-signature:" + tsig + "\r\n\r\n"
	req.Body, req.ContentLength = io.NopCloser(strings.NewReader(body)), int64(len(body))
	code, b, _ := h.send(req)
	mustStatus(t, "signed trailer put", code, b, 200, "")
	if got, _ := h.file("photos", "st.txt"); got != "hello" {
		t.Fatalf("stored %q", got)
	}
}

// signedChunk is one signed aws-chunked chunk, advancing the chain.
func signedChunk(st *signingState, data string) string {
	sum := sha256.Sum256([]byte(data))
	sig := hex.EncodeToString(hmacSHA256(st.key, chunkStringToSign(st, hex.EncodeToString(sum[:]))))
	st.prevSig = sig
	return strconv.FormatInt(int64(len(data)), 16) + ";chunk-signature=" + sig + "\r\n" + data + "\r\n"
}

func TestChecksumKinds(t *testing.T) {
	cases := map[string]string{
		"crc32": "cbf43926", "crc32c": "e3069283", "crc64nvme": "ae8b14860a799888",
		"sha1": "f7c3bc1d808e04732adf679965ccc34ca7ae3441",
	}
	for alg, want := range cases {
		h := checksumKinds[alg].newHash()
		h.Write([]byte("123456789"))
		if got := hex.EncodeToString(h.Sum(nil)); got != want {
			t.Errorf("%s(123456789) = %s; want %s", alg, got, want)
		}
	}
	if _, err := newChecksumSpec("x-amz-checksum-md4"); !errIsS3(err, errUnsupportedChecksum) {
		t.Fatalf("unknown algorithm: %v", err)
	}
}

func TestDigestReader(t *testing.T) {
	sum := sha256.Sum256([]byte("abc"))
	r := newSHA256Reader(strings.NewReader("abc"), sum[:])
	if b, err := io.ReadAll(r); err != nil || string(b) != "abc" {
		t.Fatalf("good: %q %v", b, err)
	}
	r = newSHA256Reader(strings.NewReader("abd"), sum[:])
	if _, err := io.ReadAll(r); !errIsS3(err, errSHAMismatch) {
		t.Fatalf("bad: %v", err)
	}
	if _, err := newChecksumReader(strings.NewReader(""), &checksumSpec{want: "!!", hash: sha256.New()}); !errIsS3(err, errInvalidDigest) {
		t.Fatalf("bad base64: %v", err)
	}
}

func TestLimitedBody(t *testing.T) {
	if b, err := io.ReadAll(&limitedBody{r: strings.NewReader("1234"), left: 4}); err != nil || string(b) != "1234" {
		t.Fatalf("at limit %q %v", b, err)
	}
	if _, err := io.ReadAll(&limitedBody{r: strings.NewReader("12345"), left: 4}); !errors.Is(err, errEntityTooLarge) {
		t.Fatalf("over limit %v", err)
	}
}

func TestOpenStreamNeedsDecodedLength(t *testing.T) {
	r, _ := http.NewRequest("PUT", "http://x/b/k", strings.NewReader(""))
	if _, _, err := openBody(r, payloadSpec{mode: payloadStreamUnsignedTrailer}); !errIsS3(err, errMissingDecodedLen) {
		t.Fatalf("missing decoded length: %v", err)
	}
}

func TestChunkHeaderParsing(t *testing.T) {
	sig := strings.Repeat("a", 64)
	if n, s, err := parseChunkHeader("400;chunk-signature="+sig, true); err != nil || n != 1024 || s != sig {
		t.Fatalf("signed header %d %s %v", n, s, err)
	}
	for _, bad := range []string{"", "zz", "-1", "1;chunk-signature=xyz", "1", strings.Repeat("f", 16)} {
		if _, _, err := parseChunkHeader(bad, true); err == nil {
			t.Errorf("accepted %q", bad)
		}
	}
	if _, _, err := parseChunkHeader("5;ext=1", false); err == nil {
		t.Error("unsigned chunk with an extension accepted")
	}
}

func BenchmarkChunkReader(b *testing.B) {
	data := bytes.Repeat([]byte("a"), 64<<10)
	st := exampleSigning()
	key := append([]byte(nil), st.key...)
	body := chunkedBody(data, 16<<10, chunkSeed, key, st.amzDate, st.scope)
	for b.Loop() {
		s := &signingState{key: append([]byte(nil), key...), amzDate: st.amzDate, scope: st.scope, prevSig: chunkSeed}
		_, _ = io.Copy(io.Discard, newChunkReader(bytes.NewReader(body), s, nil, int64(len(data)), false))
	}
}
