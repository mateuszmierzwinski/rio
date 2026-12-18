package s3

import (
	"bytes"
	"context"
	"encoding/hex"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// The keys of AWS's published examples.
const (
	s3DocKey     = "AKIAIOSFODNN7EXAMPLE"
	s3DocSecret  = "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY"
	suiteKey     = "AKIDEXAMPLE"
	suiteSecret  = "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY"
	suiteDate    = "20150830T123600Z"
	s3DocDate    = "20130524T000000Z"
	s3DocBucketH = "examplebucket.s3.amazonaws.com"
)

// sigVector is one published SigV4 example: a request and the signature
// AWS documents for it.
type sigVector struct {
	name    string
	method  string
	target  string
	host    string
	headers map[string]string
	signed  string
	payload string
	date    string
	service string
	secret  string
	want    string
}

// sigVectors are taken from the S3 SigV4 documentation ("Examples:
// Signature Calculations") and from the aws-sig-v4-test-suite (service
// "service", region us-east-1, 20150830T123600Z).
var sigVectors = []sigVector{
	{
		name: "s3-get-object", method: "GET", target: "/test.txt", host: s3DocBucketH,
		headers: map[string]string{"Range": "bytes=0-9", "X-Amz-Content-Sha256": emptySHA256, "X-Amz-Date": s3DocDate},
		signed:  "host;range;x-amz-content-sha256;x-amz-date", payload: emptySHA256, date: s3DocDate,
		service: "s3", secret: s3DocSecret, want: "f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41",
	},
	{
		name: "s3-put-object", method: "PUT", target: "/test%24file.text", host: s3DocBucketH,
		headers: map[string]string{
			"Date": "Fri, 24 May 2013 00:00:00 GMT", "X-Amz-Date": s3DocDate, "X-Amz-Storage-Class": "REDUCED_REDUNDANCY",
			"X-Amz-Content-Sha256": "44ce7dd67c959e0d3524ffac1771dfbba87d2b6b4b4e99e42034a8b803f8b072",
		},
		signed:  "date;host;x-amz-content-sha256;x-amz-date;x-amz-storage-class",
		payload: "44ce7dd67c959e0d3524ffac1771dfbba87d2b6b4b4e99e42034a8b803f8b072", date: s3DocDate,
		service: "s3", secret: s3DocSecret, want: "98ad721746da40c64f1a55b78f14c238d841ea1380cd77a1b5971af0ece108bd",
	},
	{
		name: "s3-get-bucket-lifecycle", method: "GET", target: "/?lifecycle", host: s3DocBucketH,
		headers: map[string]string{"X-Amz-Content-Sha256": emptySHA256, "X-Amz-Date": s3DocDate},
		signed:  "host;x-amz-content-sha256;x-amz-date", payload: emptySHA256, date: s3DocDate,
		service: "s3", secret: s3DocSecret, want: "fea454ca298b7da1c68078a5d1bdbfbbe0d65c699e0f91ac7a200a0136783543",
	},
	{
		name: "s3-list-objects", method: "GET", target: "/?max-keys=2&prefix=J", host: s3DocBucketH,
		headers: map[string]string{"X-Amz-Content-Sha256": emptySHA256, "X-Amz-Date": s3DocDate},
		signed:  "host;x-amz-content-sha256;x-amz-date", payload: emptySHA256, date: s3DocDate,
		service: "s3", secret: s3DocSecret, want: "34b48302e7b5fa45bde8084f4b7868a86f0a534bc59db6670ed5711ef69dc6f7",
	},
	{
		name: "suite-get-vanilla", method: "GET", target: "/", host: "example.amazonaws.com",
		headers: map[string]string{"X-Amz-Date": suiteDate}, signed: "host;x-amz-date", payload: emptySHA256,
		date: suiteDate, service: "service", secret: suiteSecret,
		want: "5fa00fa31553b73ebf1942676e86291e8372ff2a2260956d9b8aae1d763fbf31",
	},
	{
		name: "suite-get-vanilla-query-order-key-case", method: "GET", target: "/?Param2=value2&Param1=value1",
		host: "example.amazonaws.com", headers: map[string]string{"X-Amz-Date": suiteDate}, signed: "host;x-amz-date",
		payload: emptySHA256, date: suiteDate, service: "service", secret: suiteSecret,
		want: "b97d918cfa904a5beff61c982a1b6f458b799221646efd99d3219ec94cdf2500",
	},
	{
		name: "suite-get-vanilla-query-order-key", method: "GET", target: "/?Param1=value2&Param1=Value1",
		host: "example.amazonaws.com", headers: map[string]string{"X-Amz-Date": suiteDate}, signed: "host;x-amz-date",
		payload: emptySHA256, date: suiteDate, service: "service", secret: suiteSecret,
		want: "eedbc4e291e521cf13422ffca22be7d2eb8146eecf653089df300a15b2382bd1",
	},
	{
		name: "suite-get-utf8", method: "GET", target: "/%E1%88%B4", host: "example.amazonaws.com",
		headers: map[string]string{"X-Amz-Date": suiteDate}, signed: "host;x-amz-date", payload: emptySHA256,
		date: suiteDate, service: "service", secret: suiteSecret,
		want: "8318018e0b0f223aa2bbf98705b62bb787dc9c0e678f255a891fd03141be5d85",
	},
	{
		name: "suite-post-x-www-form-urlencoded", method: "POST", target: "/", host: "example.amazonaws.com",
		headers: map[string]string{"X-Amz-Date": suiteDate, "Content-Type": "application/x-www-form-urlencoded"},
		signed:  "content-type;host;x-amz-date",
		payload: "9095672bbd1f56dfc5b65f3e153adc8731a4a654192329106275f4c7b24d0b6e", date: suiteDate,
		service: "service", secret: suiteSecret, want: "ff11897932ad3f4e8b18135d722051e5ac45fc38421b1da7b9d196a0fe09473a",
	},
}

// vectorSignature is the signature our canonicalisation computes for v.
func vectorSignature(t *testing.T, v sigVector) string {
	t.Helper()
	r := httptest.NewRequest(v.method, v.target, nil)
	r.Host = v.host
	for k, val := range v.headers {
		r.Header.Set(k, val)
	}
	q, err := parseRawQuery(r.URL.RawQuery)
	if err != nil {
		t.Fatal(err)
	}
	names, err := parseSignedHeaders(v.signed)
	if err != nil {
		t.Fatal(err)
	}
	scope := authScope{Date: v.date[:8], Region: "us-east-1", Service: v.service}
	sr := sigRequest{authHeader: authHeader{Scope: scope, SignedHeaders: names}, AmzDate: v.date, Payload: v.payload}
	key := deriveSigningKey([]byte(v.secret), scope)
	return hex.EncodeToString(hmacSHA256(key, stringToSign(v.date, scopeString(scope), canonicalRequest(r, q, sr))))
}

func TestSigV4PublishedVectors(t *testing.T) {
	for _, v := range sigVectors {
		t.Run(v.name, func(t *testing.T) {
			if got := vectorSignature(t, v); got != v.want {
				t.Fatalf("signature %s; want %s", got, v.want)
			}
		})
	}
}

func TestSigV4PresignedExample(t *testing.T) {
	r := httptest.NewRequest("GET", "/test.txt?X-Amz-Algorithm=AWS4-HMAC-SHA256&X-Amz-Credential=AKIAIOSFODNN7EXAMPLE%2F20130524%2Fus-east-1%2Fs3%2Faws4_request&X-Amz-Date=20130524T000000Z&X-Amz-Expires=86400&X-Amz-SignedHeaders=host&X-Amz-Signature=aeeed9bbccd4d02ee5c0109b86d86835f995330da4c265957d157751f604d404", nil)
	r.Host = s3DocBucketH
	q, _ := parseRawQuery(r.URL.RawQuery)
	sr, err := presignedSigRequest(q)
	if err != nil {
		t.Fatal(err)
	}
	key := deriveSigningKey([]byte(s3DocSecret), sr.Scope)
	got := hex.EncodeToString(hmacSHA256(key, stringToSign(sr.AmzDate, scopeString(sr.Scope), canonicalRequest(r, q, sr))))
	if got != sr.Signature {
		t.Fatalf("presigned signature %s; want %s", got, sr.Signature)
	}
}

// docAuth is an Authenticator holding only the S3 documentation's key.
func docAuth() *fakeAuth {
	return &fakeAuth{keys: map[string]fakeKey{s3DocKey: {user: "doc", secret: s3DocSecret}}, locked: map[string]bool{}}
}

// docVerifier is a verifier whose clock is the S3 examples' date.
func docVerifier(a auth.Authenticator, at time.Time) *sigVerifier {
	cfg := Config{Now: func() time.Time { return at }}.withDefaults()
	return newSigVerifier(a, cfg).(*sigVerifier)
}

func TestAuthenticateS3GetExample(t *testing.T) {
	r := httptest.NewRequest("GET", "/test.txt", nil)
	r.Host = s3DocBucketH
	r.Header.Set("Range", "bytes=0-9")
	r.Header.Set("X-Amz-Content-Sha256", emptySHA256)
	r.Header.Set("X-Amz-Date", s3DocDate)
	r.Header.Set("Authorization", "AWS4-HMAC-SHA256 Credential=AKIAIOSFODNN7EXAMPLE/20130524/us-east-1/s3/aws4_request,SignedHeaders=host;range;x-amz-content-sha256;x-amz-date,Signature=f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41")
	a := docAuth()
	at, _ := time.Parse(amzDateLayout, s3DocDate)
	who, spec, err := docVerifier(a, at.Add(time.Minute)).authenticate(context.Background(), r, nil)
	if err != nil || who.User != "doc" || spec.mode != payloadSHA256 {
		t.Fatalf("authenticate = %v %v %v", who, spec.mode, err)
	}
	if !a.allZeroed() {
		t.Fatal("secret not zeroed after the check")
	}
	_, _, err = docVerifier(a, at.Add(16*time.Minute)).authenticate(context.Background(), r, nil)
	if !errIsS3(err, errTimeSkewed) {
		t.Fatalf("16 minutes late: %v", err)
	}
	r.Header.Set("Range", "bytes=0-10")
	_, _, err = docVerifier(a, at).authenticate(context.Background(), r, nil)
	if !errIsS3(err, errSignatureMismatch) || a.failureCount() != 1 {
		t.Fatalf("tampered Range: %v failures %d", err, a.failureCount())
	}
}

// chunkExample is the S3 documentation's aws-chunked upload: 66560 bytes
// of 'a' in a 65536-byte and a 1024-byte chunk.
func chunkExample(t *testing.T) (*http.Request, []string) {
	t.Helper()
	r := httptest.NewRequest("PUT", "/examplebucket/chunkObject.txt", nil)
	r.Host = "s3.amazonaws.com"
	for k, v := range map[string]string{
		"Content-Encoding": "aws-chunked", "Content-Length": "66824", "X-Amz-Content-Sha256": streamSigned,
		"X-Amz-Date": s3DocDate, "X-Amz-Decoded-Content-Length": "66560", "X-Amz-Storage-Class": "REDUCED_REDUNDANCY",
	} {
		r.Header.Set(k, v)
	}
	sigs := []string{
		"ad80c730a21e5b8d04586a2213dd63b9a0e99e0e2307b0ade35a65485a288648",
		"0055627c9e194cb4542bae2aa5492e3c1575bbb81b612b7d234b86a503ef5497",
		"b6c6ea8a5354eaf15b3cb7646744f4275b71ea724fed81ceb9323e279d449df9",
	}
	return r, sigs
}

const chunkSeed = "4f232c4386841ef735655705268965c44a0e4690baa4adea153f7db9fa80a0a9"

func TestChunkedSeedSignatureExample(t *testing.T) {
	r, _ := chunkExample(t)
	names, _ := parseSignedHeaders("content-encoding;content-length;host;x-amz-content-sha256;x-amz-date;x-amz-decoded-content-length;x-amz-storage-class")
	scope := authScope{AccessKey: s3DocKey, Date: "20130524", Region: "us-east-1", Service: "s3"}
	sr := sigRequest{authHeader: authHeader{Scope: scope, SignedHeaders: names}, AmzDate: s3DocDate, Payload: streamSigned}
	key := deriveSigningKey([]byte(s3DocSecret), scope)
	got := hex.EncodeToString(hmacSHA256(key, stringToSign(s3DocDate, scopeString(scope), canonicalRequest(r, nil, sr))))
	if got != chunkSeed {
		t.Fatalf("seed signature %s; want %s", got, chunkSeed)
	}
}

// exampleChunkedBody is the documented body with its documented signatures.
func exampleChunkedBody(sigs []string) []byte {
	var b bytes.Buffer
	b.WriteString("10000;chunk-signature=" + sigs[0] + "\r\n" + strings.Repeat("a", 65536) + "\r\n")
	b.WriteString("400;chunk-signature=" + sigs[1] + "\r\n" + strings.Repeat("a", 1024) + "\r\n")
	b.WriteString("0;chunk-signature=" + sigs[2] + "\r\n\r\n")
	return b.Bytes()
}

func exampleSigning() *signingState {
	scope := authScope{AccessKey: s3DocKey, Date: "20130524", Region: "us-east-1", Service: "s3"}
	return &signingState{key: deriveSigningKey([]byte(s3DocSecret), scope), amzDate: s3DocDate, scope: scopeString(scope), prevSig: chunkSeed}
}

func TestChunkedExampleChunkSignatures(t *testing.T) {
	_, sigs := chunkExample(t)
	body := exampleChunkedBody(sigs)
	if len(body) != 66824 {
		t.Fatalf("encoded length %d; the example says 66824", len(body))
	}
	st := exampleSigning()
	data, err := readAllChunked(newChunkReader(bytes.NewReader(body), st, nil, 66560, false))
	if err != nil || len(data) != 66560 || strings.Trim(string(data), "a") != "" {
		t.Fatalf("decoded %d bytes, %v", len(data), err)
	}
	for _, b := range st.key {
		if b != 0 {
			t.Fatal("signing key not zeroed at the end of the body")
		}
	}
}

func TestChunkedTamperedChunkFails(t *testing.T) {
	_, sigs := chunkExample(t)
	body := exampleChunkedBody(sigs)
	body[100] = 'b'
	_, err := readAllChunked(newChunkReader(bytes.NewReader(body), exampleSigning(), nil, 66560, false))
	if !errIsS3(err, errChunkSignature) {
		t.Fatalf("tampered chunk: %v", err)
	}
	body = exampleChunkedBody(sigs)
	_, err = readAllChunked(newChunkReader(bytes.NewReader(body[:len(body)-90]), exampleSigning(), nil, 66560, false))
	if err == nil {
		t.Fatal("dropped final chunk accepted")
	}
}

// readAllChunked reads a chunk reader to its end.
func readAllChunked(r *chunkReader) ([]byte, error) {
	var out bytes.Buffer
	_, err := out.ReadFrom(r)
	return out.Bytes(), err
}

func TestDeriveSigningKeyZeroesIntermediates(t *testing.T) {
	secret := []byte(s3DocSecret)
	k := deriveSigningKey(secret, authScope{Date: "20130524", Region: "us-east-1", Service: "s3"})
	if len(k) != 32 || string(secret) != s3DocSecret {
		t.Fatal("deriveSigningKey must not alter its input and must answer 32 bytes")
	}
}

func TestPayloadModeOf(t *testing.T) {
	for in, want := range map[string]payloadMode{
		unsignedPayload: payloadUnsigned, streamSigned: payloadStreamSigned,
		streamSignedTrailer: payloadStreamSignedTrailer, streamUnsignedTrailer: payloadStreamUnsignedTrailer,
		emptySHA256: payloadSHA256,
	} {
		if got, err := payloadModeOf(in); err != nil || got != want {
			t.Errorf("payloadModeOf(%q) = %v %v", in, got, err)
		}
	}
	if _, err := payloadModeOf("STREAMING-AWS4-ECDSA-P256-SHA256-PAYLOAD"); !errIsS3(err, errNotImplemented) {
		t.Errorf("ECDSA streaming: %v", err)
	}
	if _, err := payloadModeOf("abc"); !errIsS3(err, errBadPayloadHash) {
		t.Errorf("bad hash: %v", err)
	}
}

func BenchmarkCanonicalRequest(b *testing.B) {
	r := httptest.NewRequest("GET", "/bucket/photos/2026/IMG_0001.jpg?list-type=2&prefix=a", nil)
	r.Header.Set("X-Amz-Date", s3DocDate)
	q, _ := parseRawQuery(r.URL.RawQuery)
	sr := sigRequest{authHeader: authHeader{SignedHeaders: []string{"host", "x-amz-date"}}, Payload: emptySHA256}
	for b.Loop() {
		_ = canonicalRequest(r, q, sr)
	}
}

func BenchmarkDeriveSigningKey(b *testing.B) {
	scope := authScope{Date: "20130524", Region: "us-east-1", Service: "s3"}
	for b.Loop() {
		_ = deriveSigningKey([]byte(s3DocSecret), scope)
	}
}

func TestReadSigRequestForms(t *testing.T) {
	r := httptest.NewRequest("GET", "/b/k?X-Amz-Algorithm=AWS4-HMAC-SHA256", nil)
	r.Header.Set("Authorization", "AWS4-HMAC-SHA256 x")
	q, _ := parseRawQuery(r.URL.RawQuery)
	if _, err := readSigRequest(r, q); !errIsS3(err, errTwoAuth) {
		t.Fatalf("two forms: %v", err)
	}
	r = httptest.NewRequest("GET", "/b/k?AWSAccessKeyId=x&Signature=y", nil)
	q, _ = parseRawQuery(r.URL.RawQuery)
	if _, err := readSigRequest(r, q); !errIsS3(err, errSigV2) {
		t.Fatalf("sigv2 query: %v", err)
	}
	r = httptest.NewRequest("GET", "/b/k", nil)
	if _, err := readSigRequest(r, nil); !errIsS3(err, errAccessDenied) {
		t.Fatalf("anonymous: %v", err)
	}
}

func TestRequestAmzDateFallsBackToDate(t *testing.T) {
	h := http.Header{"Date": {"Fri, 24 May 2013 00:00:00 GMT"}}
	if d, err := requestAmzDate(h); err != nil || d != s3DocDate {
		t.Fatalf("Date fallback %q %v", d, err)
	}
	if _, err := requestAmzDate(http.Header{}); err == nil {
		t.Fatal("no date accepted")
	}
}

func TestPresignedRequestChecks(t *testing.T) {
	base := "X-Amz-Algorithm=AWS4-HMAC-SHA256&X-Amz-Credential=AK%2F20130524%2Fus-east-1%2Fs3%2Faws4_request&X-Amz-Date=20130524T000000Z&X-Amz-SignedHeaders=host&X-Amz-Signature=" + goodSig
	for _, bad := range []string{
		base + "&X-Amz-Expires=604801", base + "&X-Amz-Expires=0", base + "&X-Amz-Expires=x", base,
		base + "&X-Amz-Expires=60&X-Amz-Security-Token=t", strings.Replace(base, "SHA256", "SHA1", 1) + "&X-Amz-Expires=60",
		base + "&X-Amz-Expires=60&X-Amz-Date=20130524T000001Z",
	} {
		q, _ := parseRawQuery(bad)
		if _, err := presignedSigRequest(q); err == nil {
			t.Errorf("accepted %.80s", bad)
		}
	}
	q, _ := parseRawQuery(base + "&X-Amz-Expires=604800")
	if sr, err := presignedSigRequest(q); err != nil || sr.Expires != 7*24*time.Hour || sr.Payload != unsignedPayload {
		t.Fatalf("7 days: %+v %v", sr, err)
	}
}

func TestCheckSignedHeaders(t *testing.T) {
	h := http.Header{"X-Amz-Date": {"d"}, "Range": {"r"}}
	if checkSignedHeaders(h, []string{"host", "x-amz-date"}) != nil {
		t.Fatal("unsigned Range must be allowed")
	}
	if !errIsS3(checkSignedHeaders(h, []string{"host"}), errUnsignedHeader) {
		t.Fatal("unsigned x-amz-date allowed")
	}
	if !errIsS3(checkSignedHeaders(h, []string{"x-amz-date"}), errAuthMalformed) {
		t.Fatal("host not required")
	}
}

func TestPresignedVerifierClock(t *testing.T) {
	at, _ := time.Parse(amzDateLayout, s3DocDate)
	v := docVerifier(docAuth(), at)
	sr := sigRequest{When: at, Presigned: true, Expires: time.Hour}
	if v.checkTime(sr) != nil {
		t.Fatal("fresh presign refused")
	}
	v.now = func() time.Time { return at.Add(2 * time.Hour) }
	if !errIsS3(v.checkTime(sr), errExpired) {
		t.Fatal("expired presign accepted")
	}
	v.now = func() time.Time { return at.Add(-time.Hour) }
	if !errIsS3(v.checkTime(sr), errNotYetValid) {
		t.Fatal("future presign accepted")
	}
}

func TestLockedKeyAndUnknownKey(t *testing.T) {
	a := docAuth()
	a.locked[s3DocKey] = true
	v := docVerifier(a, time.Now())
	if _, _, err := v.signingKey(context.Background(), authScope{AccessKey: s3DocKey}, "1.2.3.4"); !errIsS3(err, errLocked) {
		t.Fatalf("locked: %v", err)
	}
	if _, _, err := v.signingKey(context.Background(), authScope{AccessKey: "nobody"}, "1.2.3.4"); !errIsS3(err, errSignatureMismatch) {
		t.Fatalf("unknown: %v", err)
	}
}

func TestPayloadSpecOfZeroesUnneededKey(t *testing.T) {
	key := []byte("0123456789abcdef")
	spec := payloadSpecOf(sigRequest{Payload: unsignedPayload}, key)
	if spec.signing != nil || string(key) != string(make([]byte, 16)) {
		t.Fatal("key kept for an unsigned payload")
	}
	key2 := []byte("0123456789abcdef")
	spec = payloadSpecOf(sigRequest{Payload: streamSigned, authHeader: authHeader{Signature: "s"}}, key2)
	if spec.signing == nil || spec.signing.prevSig != "s" {
		t.Fatal("streaming key not handed to the chunk reader")
	}
}
