package s3

import (
	"context"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// The x-amz-content-sha256 values that are not a hash.
const (
	unsignedPayload       = "UNSIGNED-PAYLOAD"
	streamSigned          = "STREAMING-AWS4-HMAC-SHA256-PAYLOAD"
	streamSignedTrailer   = "STREAMING-AWS4-HMAC-SHA256-PAYLOAD-TRAILER"
	streamUnsignedTrailer = "STREAMING-UNSIGNED-PAYLOAD-TRAILER"
	emptySHA256           = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
	maxPresignSeconds     = 7 * 24 * 3600 // 604800: S3's own limit on X-Amz-Expires
	presignSignatureParam = "X-Amz-Signature"
)

// The other SigV4 parameters read from more than one place.
const (
	paramAlgorithm     = "X-Amz-Algorithm"
	paramCredential    = "X-Amz-Credential" // #nosec G101 -- the name of a SigV4 query parameter, not a credential
	paramDate          = "X-Amz-Date"
	paramContentSHA256 = "X-Amz-Content-Sha256"
)

// presignParams are the query parameters of a presigned URL, each of which
// must appear at most once.
var presignParams = []string{
	paramAlgorithm, paramCredential, paramDate, "X-Amz-Expires",
	"X-Amz-SignedHeaders", presignSignatureParam, paramContentSHA256,
}

// sigVerifier checks AWS Signature Version 4 on every request.
type sigVerifier struct {
	auth   auth.Authenticator
	region string
	skew   time.Duration
	now    func() time.Time
}

// newSigVerifier is the verifier for a configured region and clock.
func newSigVerifier(a auth.Authenticator, cfg Config) requestVerifier {
	return &sigVerifier{auth: a, region: cfg.Region, skew: cfg.MaxClockSkew, now: cfg.Now}
}

// authenticate checks a request's signature and answers who signed it and
// how its body is protected. The secret is fetched, turned into the
// signing key and zeroed at once (Rule 22); the key itself is zeroed here
// unless a streaming body still needs it, in which case the chunk reader
// owns it and zeroes it when the body ends. A mismatch is reported back
// through S3Failed, so a forged signature counts towards the lockout.
func (v *sigVerifier) authenticate(ctx context.Context, r *http.Request, q url.Values) (auth.Principal, payloadSpec, error) {
	sr, err := readSigRequest(r, q)
	if err == nil {
		err = v.checkRequest(r, sr)
	}
	if err != nil {
		return auth.Principal{}, payloadSpec{}, err
	}
	ip := clientIP(r.RemoteAddr)
	who, key, err := v.signingKey(ctx, sr.Scope, ip)
	if err != nil {
		return auth.Principal{}, payloadSpec{}, err
	}
	sts := stringToSign(sr.AmzDate, scopeString(sr.Scope), canonicalRequest(r, q, sr))
	if !hmac.Equal([]byte(hex.EncodeToString(hmacSHA256(key, sts))), []byte(sr.Signature)) {
		zeroBytes(key)
		v.auth.S3Failed(ctx, sr.Scope.AccessKey, ip)
		return auth.Principal{}, payloadSpec{}, errSignatureMismatch
	}
	return who, payloadSpecOf(sr, key), nil
}

// readSigRequest finds the request's signature, in its Authorization
// header or its query, and refuses a request carrying both, none, or a
// Signature Version 2 one.
func readSigRequest(r *http.Request, q url.Values) (sigRequest, error) {
	hdr := r.Header.Get("Authorization")
	presigned := q.Has(paramAlgorithm) || q.Has(paramCredential) || q.Has(presignSignatureParam)
	switch {
	case hdr != "" && presigned:
		return sigRequest{}, errTwoAuth
	case strings.HasPrefix(hdr, "AWS ") || q.Has("AWSAccessKeyId"):
		return sigRequest{}, errSigV2
	case hdr != "":
		return headerSigRequest(r, hdr)
	case presigned:
		return presignedSigRequest(q)
	default:
		return sigRequest{}, errAccessDenied
	}
}

// headerSigRequest is the Authorization-header form: the date from
// x-amz-date (or Date), the payload hash from x-amz-content-sha256, which
// S3 requires.
func headerSigRequest(r *http.Request, hdr string) (sigRequest, error) {
	ah, err := parseAuthorization(hdr)
	if err != nil {
		return sigRequest{}, err
	}
	amzDate, err := requestAmzDate(r.Header)
	if err != nil {
		return sigRequest{}, err
	}
	when, err := parseAmzDate(amzDate)
	if err != nil {
		return sigRequest{}, err
	}
	payload := r.Header.Get(paramContentSHA256)
	if payload == "" {
		return sigRequest{}, errMissingSHA
	}
	return sigRequest{authHeader: ah, AmzDate: amzDate, When: when, Payload: payload}, nil
}

// requestAmzDate is the signing time a header-signed request names:
// x-amz-date, or the Date header converted to the same form.
func requestAmzDate(h http.Header) (string, error) {
	if v := h.Get(paramDate); v != "" {
		return v, nil
	}
	t, err := http.ParseTime(h.Get("Date"))
	if err != nil {
		return "", errAuthMalformed
	}
	return t.UTC().Format(amzDateLayout), nil
}

// presignedSigRequest is the query form: algorithm, credential, date,
// expiry (1 s to 7 days), signed headers and signature, each exactly once.
// The payload is UNSIGNED-PAYLOAD unless the URL itself names a hash.
func presignedSigRequest(q url.Values) (sigRequest, error) {
	for _, p := range presignParams {
		if len(q[p]) > 1 {
			return sigRequest{}, errQueryAuthMalformed
		}
	}
	if q.Get(paramAlgorithm) != authAlgorithm || q.Has("X-Amz-Security-Token") {
		return sigRequest{}, errQueryAuthMalformed
	}
	ah, err := authFromFields(q.Get(paramCredential), q.Get("X-Amz-SignedHeaders"), q.Get(presignSignatureParam), errQueryAuthMalformed)
	if err != nil {
		return sigRequest{}, err
	}
	when, err := parseAmzDate(q.Get(paramDate))
	if err != nil {
		return sigRequest{}, errQueryAuthMalformed
	}
	expires, err := parseExpires(q.Get("X-Amz-Expires"))
	if err != nil {
		return sigRequest{}, err
	}
	payload := q.Get(paramContentSHA256)
	if payload == "" {
		payload = unsignedPayload
	}
	return sigRequest{authHeader: ah, AmzDate: q.Get(paramDate), When: when, Payload: payload, Presigned: true, Expires: expires}, nil
}

// parseExpires reads X-Amz-Expires: whole seconds, 1 to 604800.
func parseExpires(s string) (time.Duration, error) {
	n, err := strconv.Atoi(s)
	if !allDigits(s) || err != nil || n < 1 || n > maxPresignSeconds {
		return 0, errExpiresRange
	}
	return time.Duration(n) * time.Second, nil
}

// checkRequest applies every check that needs no secret: scope, time,
// signed headers and payload mode — so a malformed request never costs a
// key lookup.
func (v *sigVerifier) checkRequest(r *http.Request, sr sigRequest) error {
	if sr.Scope.Date != sr.AmzDate[:8] {
		return errAuthMalformed
	}
	if sr.Scope.Region != v.region || sr.Scope.Service != "s3" {
		return errWrongRegion
	}
	if err := v.checkTime(sr); err != nil {
		return err
	}
	if err := checkSignedHeaders(r.Header, sr.SignedHeaders); err != nil {
		return err
	}
	_, err := payloadModeOf(sr.Payload)
	return err
}

// checkTime is the freshness rule: a header-signed request within the
// clock skew of now; a presigned one not dated in the future (past the
// skew) and not past its expiry.
func (v *sigVerifier) checkTime(sr sigRequest) error {
	now := v.now()
	if sr.Presigned {
		if sr.When.Sub(now) > v.skew {
			return errNotYetValid
		}
		if now.After(sr.When.Add(sr.Expires)) {
			return errExpired
		}
		return nil
	}
	if d := now.Sub(sr.When); d > v.skew || d < -v.skew {
		return errTimeSkewed
	}
	return nil
}

// checkSignedHeaders requires host to be signed, and every x-amz-* header
// the request carries: an unsigned one could be swapped in transit (a
// copy source, a decoded length, a date) without breaking the signature.
func checkSignedHeaders(h http.Header, signed []string) error {
	set := make(map[string]bool, len(signed))
	for _, s := range signed {
		set[s] = true
	}
	if !set["host"] {
		return errAuthMalformed
	}
	for name := range h {
		ln := strings.ToLower(name)
		if strings.HasPrefix(ln, "x-amz-") && !set[ln] {
			return errUnsignedHeader
		}
	}
	return nil
}

// payloadModeOf reads x-amz-content-sha256 (or the presigned default).
func payloadModeOf(p string) (payloadMode, error) {
	switch p {
	case unsignedPayload:
		return payloadUnsigned, nil
	case streamSigned:
		return payloadStreamSigned, nil
	case streamSignedTrailer:
		return payloadStreamSignedTrailer, nil
	case streamUnsignedTrailer:
		return payloadStreamUnsignedTrailer, nil
	}
	if isLowerHex(p, sha256.Size*2) {
		return payloadSHA256, nil
	}
	if strings.HasPrefix(p, "STREAMING-") {
		return 0, errNotImplemented
	}
	return 0, errBadPayloadHash
}

// payloadSpecOf is the body protection a verified request declared. It
// takes ownership of the signing key: kept for a signed stream, zeroed
// otherwise.
func payloadSpecOf(sr sigRequest, key []byte) payloadSpec {
	mode, _ := payloadModeOf(sr.Payload)
	spec := payloadSpec{mode: mode}
	switch mode {
	case payloadStreamSigned, payloadStreamSignedTrailer:
		spec.signing = &signingState{key: key, amzDate: sr.AmzDate, scope: scopeString(sr.Scope), prevSig: sr.Signature}
		return spec
	case payloadSHA256:
		spec.sha256, _ = hex.DecodeString(sr.Payload)
	}
	zeroBytes(key)
	return spec
}

// signingKey fetches the access key's secret, derives the signing key and
// zeroes the secret. An unknown key answers SignatureDoesNotMatch, like a
// wrong secret, so the answer does not tell which keys exist.
func (v *sigVerifier) signingKey(ctx context.Context, scope authScope, ip string) (auth.Principal, []byte, error) {
	who, secret, err := v.auth.S3Key(ctx, scope.AccessKey, ip)
	if err != nil {
		secret.Zero()
		if errors.Is(err, auth.ErrLocked) {
			return auth.Principal{}, nil, errLocked
		}
		return auth.Principal{}, nil, errSignatureMismatch
	}
	key := deriveSigningKey(secret, scope)
	secret.Zero()
	return who, key, nil
}

// canonicalRequest is SigV4's CanonicalRequest. The path is the decoded
// path UriEncoded once (S3 does not double-encode), the query is what the
// handlers will read, and a presigned URL leaves its own signature out.
func canonicalRequest(r *http.Request, q url.Values, sr sigRequest) string {
	skip := ""
	if sr.Presigned {
		skip = presignSignatureParam
	}
	path := r.URL.Path
	if path == "" {
		path = "/"
	}
	return strings.Join([]string{
		r.Method,
		uriEncode(path, false),
		canonicalQuery(q, skip),
		canonicalHeaders(r, sr.SignedHeaders),
		strings.Join(sr.SignedHeaders, ";"),
		sr.Payload,
	}, "\n")
}

// canonicalHeaders is "name:value\n" for each signed header, in order.
func canonicalHeaders(r *http.Request, signed []string) string {
	var b strings.Builder
	for _, name := range signed {
		b.WriteString(name)
		b.WriteByte(':')
		b.WriteString(headerValue(r, name))
		b.WriteByte('\n')
	}
	return b.String()
}

// headerValue is one header as signed: values trimmed and joined by ",".
// net/http moves Host and Transfer-Encoding out of the header map, and may
// drop Content-Length, so those are taken from where it put them.
func headerValue(r *http.Request, name string) string {
	switch name {
	case "host":
		return r.Host
	case "transfer-encoding":
		return strings.Join(r.TransferEncoding, ",")
	}
	vals := r.Header.Values(name)
	if len(vals) == 0 && name == "content-length" && r.ContentLength >= 0 {
		return strconv.FormatInt(r.ContentLength, 10)
	}
	out := make([]string, len(vals))
	for i, v := range vals {
		out[i] = trimHeaderValue(v)
	}
	return strings.Join(out, ",")
}

// stringToSign is SigV4's StringToSign for a request.
func stringToSign(amzDate, scope, creq string) string {
	sum := sha256.Sum256([]byte(creq))
	return authAlgorithm + "\n" + amzDate + "\n" + scope + "\n" + hex.EncodeToString(sum[:])
}

// scopeString is a credential scope as signed: date/region/service/aws4_request.
func scopeString(s authScope) string {
	return s.Date + "/" + s.Region + "/" + s.Service + "/" + scopeTerminator
}

// deriveSigningKey is SigV4's signing key: HMAC chained over date, region,
// service and "aws4_request", starting from "AWS4"+secret. Every
// intermediate key is zeroed; the caller zeroes the result.
func deriveSigningKey(secret []byte, s authScope) []byte {
	k := make([]byte, 0, 4+len(secret))
	k = append(k, "AWS4"...)
	k = append(k, secret...)
	for _, part := range []string{s.Date, s.Region, s.Service, scopeTerminator} {
		next := hmacSHA256(k, part)
		zeroBytes(k)
		k = next
	}
	return k
}

// hmacSHA256 is HMAC-SHA256(key, data).
func hmacSHA256(key []byte, data string) []byte {
	m := hmac.New(sha256.New, key)
	m.Write([]byte(data))
	return m.Sum(nil)
}
